#include <QApplication>
#include <QAction>
#include <QContextMenuEvent>
#include <QCursor>
#include <QDateTime>
#include <QDBusArgument>
#include <QDBusConnection>
#include <QDBusError>
#include <QDBusMessage>
#include <QDBusObjectPath>
#include <QDBusPendingCallWatcher>
#include <QDBusVariant>
#include <QDir>
#include <QElapsedTimer>
#include <QEvent>
#include <QFile>
#include <QFileInfo>
#include <QFont>
#include <QFontDatabase>
#include <QFontMetrics>
#include <QGuiApplication>
#include <QIcon>
#include <QKeyEvent>
#include <QLocalServer>
#include <QLocalSocket>
#include <QMap>
#include <QMenu>
#include <QMessageBox>
#include <QMouseEvent>
#include <QPainter>
#include <QPainterPath>
#include <QProcess>
#include <QRegularExpression>
#include <QScreen>
#include <QSet>
#include <QSettings>
#include <QStandardPaths>
#include <QStringConverter>
#include <QSystemTrayIcon>
#include <QTextStream>
#include <QTimer>
#include <QVector>
#include <QLinearGradient>
#include <QPointF>
#include <QRectF>
#include <QStringList>
#include <QWidget>
#include <QWheelEvent>

#include <algorithm>
#include <cmath>
#include <functional>
#include <memory>

#include <unistd.h>

#ifndef M_PI
#define M_PI 3.14159265358979323846
#endif

// ---------------------------------------------------------------------------
// Constants
// ---------------------------------------------------------------------------

static const char* kAgentPath = "/org/sweetger/BluetoothAgent";
static const char* kServiceName = "bluetooth-panel-sweetger";
static const char* kAdminHelper = "/usr/lib/bluetooth-panel-sweetger/bt-admin-helper.sh";
static const char* kVersion = "1.4";

// ---------------------------------------------------------------------------
// Data helpers
// ---------------------------------------------------------------------------

struct Device {
    QString name;
    QString mac;
    QString path;
    QString icon;
    bool connected = false;
    bool paired = false;
    bool trusted = false;
    bool blocked = false;
    bool named = false;
    bool serial = false;
    bool hasRssi = false;
    int rssi = 0;
};

static QString fontFamily() {
    static QString family;
    if (!family.isEmpty()) return family;
    const QStringList families = QFontDatabase::families();
    if (families.contains(QStringLiteral("Noto Sans CJK SC"))) family = QStringLiteral("Noto Sans CJK SC");
    else if (families.contains(QStringLiteral("Noto Sans CJK"))) family = QStringLiteral("Noto Sans CJK");
    else if (families.contains(QStringLiteral("WenQuanYi Micro Hei"))) family = QStringLiteral("WenQuanYi Micro Hei");
    else family = QStringLiteral("DejaVu Sans");
    return family;
}

static bool macLike(const QString& s) {
    static const QRegularExpression re(
        QStringLiteral("^\\s*(?:[0-9A-Fa-f]{2}[:-]){5}[0-9A-Fa-f]{2}\\s*$"));
    return re.match(s).hasMatch();
}

// BlueZ reports "Alias" as a dashed MAC address for many BLE advertisers that
// never sent a name.  Treating that as a name is the old "MAC only" bug.
static QString displayNameFor(const QString& name, const QString& alias, bool* named) {
    const auto usable = [](const QString& raw) {
        const QString t = raw.trimmed();
        return !t.isEmpty() && !macLike(t) &&
               t.compare(QStringLiteral("Unknown"), Qt::CaseInsensitive) != 0 &&
               t.compare(QStringLiteral("未知设备")) != 0;
    };
    if (usable(name)) { *named = true; return name.trimmed(); }
    if (usable(alias)) { *named = true; return alias.trimmed(); }
    *named = false;
    return QStringLiteral("未命名设备");
}

// Many cheap BLE bridges advertise a UART/serial name and no standard
// profile, which makes the nearby list fill with near-identical entries.
static bool isSerialDevice(const QString& name, const QString& icon,
                           const QStringList& uuids) {
    const QString n = name.toLower();
    static const QStringList keys = {
        QStringLiteral("uart"), QStringLiteral("serial"), QStringLiteral("spp"),
        QStringLiteral("com port"), QStringLiteral("hc-05"), QStringLiteral("hc-06"),
        QStringLiteral("hm-10"), QStringLiteral("jdy-"), QStringLiteral("bt05"),
        QStringLiteral("bt-05"), QStringLiteral("cc2541"), QStringLiteral("串口"),
        QStringLiteral("蓝牙串口"), QStringLiteral("usb-serial")
    };
    for (const QString& key : keys)
        if (n.contains(key)) return true;
    for (QString uuid : uuids) {
        uuid = uuid.toLower();
        if (uuid.startsWith(QStringLiteral("00001101-"))) return true; // Serial Port
        if (uuid.startsWith(QStringLiteral("6e400001-"))) return true; // Nordic UART
        if (uuid.startsWith(QStringLiteral("0000ffe0-")) ||
            uuid.startsWith(QStringLiteral("0000ffe1-"))) return true; // HM-10 UART
        if (uuid.startsWith(QStringLiteral("0000fff0-")) ||
            uuid.startsWith(QStringLiteral("0000fff1-"))) return true;
    }
    Q_UNUSED(icon);
    return false;
}

static QString autostartPath() {
    return QStandardPaths::writableLocation(QStandardPaths::ConfigLocation) +
           QStringLiteral("/autostart/bluetooth-panel-sweetger.desktop");
}

static bool autostartEnabled() { return QFile::exists(autostartPath()); }

static void writeAutostart(bool on) {
    const QString path = autostartPath();
    if (!on) { QFile::remove(path); return; }
    QDir().mkpath(QFileInfo(path).absolutePath());
    QFile f(path);
    if (!f.open(QIODevice::WriteOnly | QIODevice::Truncate | QIODevice::Text)) return;
    QTextStream ts(&f);
    ts << "[Desktop Entry]\n"
       << "Type=Application\n"
       << "Name=蓝牙快控 Sweetger\n"
       << "Name[en]=Bluetooth Panel Sweetger\n"
       << "Comment=Bluetooth quick panel\n"
       << "Exec=\"" << QCoreApplication::applicationFilePath() << "\" --startup\n"
       << "Icon=bluetooth-panel-sweetger\n"
       << "Terminal=false\n"
       << "X-GNOME-Autostart-enabled=true\n";
}

static QString bluemanOverridePath() {
    return QStandardPaths::writableLocation(QStandardPaths::ConfigLocation) +
           QStringLiteral("/autostart/blueman.desktop");
}

static bool bluemanHidden() {
    QSettings ini(bluemanOverridePath(), QSettings::IniFormat);
    return ini.value(QStringLiteral("Desktop Entry/Hidden"), false).toBool();
}

// Hide Blueman's tray icon per-user without touching the system-wide file.
// Reversible: removing the override restores the packaged autostart entry.
static void setBluemanHidden(bool hidden) {
    const QString path = bluemanOverridePath();
    if (hidden) {
        QDir().mkpath(QFileInfo(path).absolutePath());
        QFile f(path);
        if (f.open(QIODevice::WriteOnly | QIODevice::Truncate | QIODevice::Text)) {
            QTextStream ts(&f);
            ts << "[Desktop Entry]\n"
               << "Type=Application\n"
               << "Name=Blueman Applet\n"
               << "Exec=blueman-applet\n"
               << "Hidden=true\n"
               << "X-GNOME-Autostart-enabled=false\n";
        }
        const QString uid = QString::number(getuid());
        QProcess::execute(QStringLiteral("pkill"),
                          {QStringLiteral("-u"), uid, QStringLiteral("-f"),
                           QStringLiteral("blueman-applet")});
        QProcess::execute(QStringLiteral("pkill"),
                          {QStringLiteral("-u"), uid, QStringLiteral("-f"),
                           QStringLiteral("blueman-tray")});
    } else {
        QFile::remove(path);
        if (!QStandardPaths::findExecutable(QStringLiteral("blueman-applet")).isEmpty())
            QProcess::startDetached(QStringLiteral("blueman-applet"), {});
    }
}

static bool launchDetached(const QString& program, const QStringList& args = {}) {
    if (QStandardPaths::findExecutable(program).isEmpty()) return false;
    return QProcess::startDetached(program, args);
}

static bool openSystemBluetoothSettings() {
    const QString desktop = qEnvironmentVariable("XDG_CURRENT_DESKTOP");
    if (desktop.contains(QStringLiteral("Cinnamon"), Qt::CaseInsensitive) &&
        launchDetached(QStringLiteral("blueman-manager")))
        return true;
    if (launchDetached(QStringLiteral("cinnamon-settings"), {QStringLiteral("bluetooth")}))
        return true;
    if (launchDetached(QStringLiteral("blueman-manager"))) return true;
    if (launchDetached(QStringLiteral("gnome-control-center"), {QStringLiteral("bluetooth")}))
        return true;
    if (launchDetached(QStringLiteral("systemsettings5"), {QStringLiteral("kcm_bluetooth")}))
        return true;
    return false;
}

// ---------------------------------------------------------------------------
// BlueZ D-Bus backend
// ---------------------------------------------------------------------------

struct ManagedObjects {
    // object path -> interface -> properties
    QMap<QString, QMap<QString, QVariantMap>> objects;
};

static bool demarshalManaged(const QVariant& value, ManagedObjects* out) {
    if (!value.isValid() || value.userType() != qMetaTypeId<QDBusArgument>()) return false;
    const QDBusArgument arg = value.value<QDBusArgument>();
    if (arg.currentType() != QDBusArgument::MapType) return false;

    arg.beginMap(); // a{oa{sa{sv}}}
    while (!arg.atEnd()) {
        arg.beginMapEntry();
        QDBusObjectPath path;
        arg >> path;
        QMap<QString, QVariantMap> interfaces;
        arg.beginMap(); // a{sa{sv}}
        while (!arg.atEnd()) {
            arg.beginMapEntry();
            QString iface;
            QVariantMap props;
            arg >> iface >> props;
            arg.endMapEntry();
            interfaces.insert(iface, props);
        }
        arg.endMap();
        arg.endMapEntry();
        out->objects.insert(path.path(), interfaces);
    }
    arg.endMap();
    return true;
}

// Pairing agent.  "NoInputNoOutput" makes BlueZ use Just Works for devices
// that do not require a PIN, and auto-accepts confirmation requests.
class PairingAgent : public QObject {
    Q_OBJECT
    Q_CLASSINFO("D-Bus Interface", "org.bluez.Agent1")

public:
    explicit PairingAgent(QObject* parent = nullptr) : QObject(parent) {}

public slots:
    Q_SCRIPTABLE void Release() {}
    Q_SCRIPTABLE QString RequestPinCode(const QDBusObjectPath&) { return QStringLiteral("0000"); }
    Q_SCRIPTABLE void DisplayPinCode(const QDBusObjectPath&, const QString&) {}
    Q_SCRIPTABLE uint RequestPasskey(const QDBusObjectPath&) { return 0; }
    Q_SCRIPTABLE void DisplayPasskey(const QDBusObjectPath&, uint, ushort) {}
    Q_SCRIPTABLE void RequestConfirmation(const QDBusObjectPath&, uint) {}
    Q_SCRIPTABLE void RequestAuthorization(const QDBusObjectPath&) {}
    Q_SCRIPTABLE void AuthorizeService(const QDBusObjectPath&, const QString&) {}
    Q_SCRIPTABLE void Cancel() {}
};

class Bt : public QObject {
    Q_OBJECT

public:
    explicit Bt(QObject* parent = nullptr);
    ~Bt() override;

    bool present() const { return m_present; }
    bool powered() const { return m_powered; }
    bool scanning() const { return m_scanning; }
    bool discoverable() const { return m_discoverable; }
    QString adapterAlias() const { return m_alias; }
    QString adapterAddress() const { return m_address; }
    QVector<Device> devices() const { return m_devices; }
    int hidden() const { return m_hidden; }
    int serialHidden() const { return m_serialHidden; }
    bool hideSerialDevices() const { return m_hideSerial; }
    bool deviceAttached(const QString& mac) const { return m_devicePaths.contains(mac); }

public slots:
    void refresh();
    void setPowered(bool on);
    void setDiscoverable(bool on);
    void startScan();
    void stopScan();
    void connectDevice(const QString& mac);
    void disconnectDevice(const QString& mac);
    void toggleConnection(const QString& mac);
    void pairDevice(const QString& mac);
    void removeDevice(const QString& mac);
    void setHideSerialDevices(bool hide);
    void startAdmin(const QString& action);
    void claimDefaultAgent();

signals:
    void stateChanged();
    void devicesChanged();
    void scanStarted();
    void scanFinished();
    void busyChanged(bool busy);
    void message(const QString& text);
    void failed(const QString& text);

private slots:
    void onPropertiesChanged(const QString& interface, const QVariantMap& changed,
                             const QStringList& invalidated);

private:
    void parseObjects(const QVariant& value);
    void setProperty(const QString& path, const QString& iface, const QString& prop,
                     const QVariant& value,
                     std::function<void(bool, const QString&)> done);
    void callDevice(const QString& mac, const QString& method, int timeoutMs,
                    std::function<void(bool, const QString&, const QString&)> done);
    void pairThenConnect(const QString& mac);
    void registerAgent();
    void setTrusted(const QString& path, bool trusted);
    void finishScanNow();
    QString pathForMac(const QString& mac) const;
    Device deviceForMac(const QString& mac) const;

    QDBusConnection m_bus;
    QTimer m_poll;
    QTimer m_scanTimer;
    QElapsedTimer m_scanElapsed;
    PairingAgent* m_agent = nullptr;

    QString m_adapterPath;
    QString m_alias;
    QString m_address;
    QVector<Device> m_devices;
    QMap<QString, QString> m_devicePaths; // mac -> object path
    QSet<QString> m_pairAttempted;
    QString m_pendingConnect;
    QString m_signature;
    int m_hidden = 0;
    int m_serialHidden = 0;
    bool m_present = false;
    bool m_powered = false;
    bool m_discovering = false;
    bool m_discoverable = false;
    bool m_scanning = false;
    bool m_sawDiscovering = false;
    bool m_fetching = false;
    bool m_busy = false;
    bool m_scanAfterPower = false;
    bool m_unavailableReported = false;
    bool m_hideSerial = true;
};

Bt::Bt(QObject* parent)
    : QObject(parent),
      m_bus(QDBusConnection::systemBus()) {
    if (m_bus.isConnected()) {
        m_bus.connect(QStringLiteral("org.bluez"), QString(),
                      QStringLiteral("org.freedesktop.DBus.Properties"),
                      QStringLiteral("PropertiesChanged"), this,
                      SLOT(onPropertiesChanged(QString,QVariantMap,QStringList)));
        registerAgent();
    } else {
        emit failed(QStringLiteral("无法连接到系统 D-Bus"));
    }

    m_poll.setInterval(1000);
    connect(&m_poll, &QTimer::timeout, this, &Bt::refresh);
    m_poll.start();

    m_scanTimer.setSingleShot(true);
    connect(&m_scanTimer, &QTimer::timeout, this, &Bt::stopScan);

    // Blueman may own the default pairing agent at login.  Re-claim shortly
    // after startup, once the tray takeover has stopped it.
    QTimer::singleShot(1500, this, &Bt::claimDefaultAgent);
    QTimer::singleShot(4000, this, &Bt::claimDefaultAgent);

    refresh();
}

Bt::~Bt() {
    if (m_bus.isConnected() && m_agent) {
        QDBusMessage unreg = QDBusMessage::createMethodCall(
            QStringLiteral("org.bluez"), QStringLiteral("/org/bluez"),
            QStringLiteral("org.bluez.AgentManager1"), QStringLiteral("UnregisterAgent"));
        unreg << QVariant::fromValue(QDBusObjectPath(QString::fromLatin1(kAgentPath)));
        m_bus.call(unreg, QDBus::Block, 1000);
        m_bus.unregisterObject(QString::fromLatin1(kAgentPath));
    }
}

void Bt::registerAgent() {
    m_agent = new PairingAgent(this);
    if (!m_bus.registerObject(QString::fromLatin1(kAgentPath), m_agent,
                              QDBusConnection::ExportAllSlots))
        return;
    QDBusMessage reg = QDBusMessage::createMethodCall(
        QStringLiteral("org.bluez"), QStringLiteral("/org/bluez"),
        QStringLiteral("org.bluez.AgentManager1"), QStringLiteral("RegisterAgent"));
    reg << QVariant::fromValue(QDBusObjectPath(QString::fromLatin1(kAgentPath)))
        << QStringLiteral("NoInputNoOutput");
    m_bus.asyncCall(reg, 5000);

    QDBusMessage def = QDBusMessage::createMethodCall(
        QStringLiteral("org.bluez"), QStringLiteral("/org/bluez"),
        QStringLiteral("org.bluez.AgentManager1"), QStringLiteral("RequestDefaultAgent"));
    def << QVariant::fromValue(QDBusObjectPath(QString::fromLatin1(kAgentPath)));
    m_bus.asyncCall(def, 5000);
}

void Bt::claimDefaultAgent() {
    if (!m_bus.isConnected()) return;
    QDBusMessage reg = QDBusMessage::createMethodCall(
        QStringLiteral("org.bluez"), QStringLiteral("/org/bluez"),
        QStringLiteral("org.bluez.AgentManager1"), QStringLiteral("RegisterAgent"));
    reg << QVariant::fromValue(QDBusObjectPath(QString::fromLatin1(kAgentPath)))
        << QStringLiteral("NoInputNoOutput");
    m_bus.asyncCall(reg, 5000);
    QDBusMessage def = QDBusMessage::createMethodCall(
        QStringLiteral("org.bluez"), QStringLiteral("/org/bluez"),
        QStringLiteral("org.bluez.AgentManager1"), QStringLiteral("RequestDefaultAgent"));
    def << QVariant::fromValue(QDBusObjectPath(QString::fromLatin1(kAgentPath)));
    m_bus.asyncCall(def, 5000);
}

void Bt::onPropertiesChanged(const QString& interface, const QVariantMap& changed,
                             const QStringList& invalidated) {
    Q_UNUSED(interface);
    Q_UNUSED(changed);
    Q_UNUSED(invalidated);
    // Coalesce bursts of property updates into one refresh.
    QTimer::singleShot(120, this, &Bt::refresh);
}

void Bt::refresh() {
    if (m_fetching) return;
    m_fetching = true;
    QDBusMessage msg = QDBusMessage::createMethodCall(
        QStringLiteral("org.bluez"), QStringLiteral("/"),
        QStringLiteral("org.freedesktop.DBus.ObjectManager"),
        QStringLiteral("GetManagedObjects"));
    auto* watcher = new QDBusPendingCallWatcher(m_bus.asyncCall(msg, 4000), this);
    connect(watcher, &QDBusPendingCallWatcher::finished, this,
            [this](QDBusPendingCallWatcher* w) {
                m_fetching = false;
                const QDBusError err = w->error();
                const QDBusMessage reply = w->reply();
                w->deleteLater();
                if (err.isValid() || reply.type() == QDBusMessage::ErrorMessage) {
                    const bool wasPresent = m_present;
                    m_present = false;
                    m_powered = false;
                    m_discovering = false;
                    if (m_scanning) finishScanNow();
                    m_devices.clear();
                    m_devicePaths.clear();
                    if (wasPresent || !m_unavailableReported) {
                        m_unavailableReported = true;
                        emit stateChanged();
                        emit devicesChanged();
                        emit failed(QStringLiteral("无法连接 BlueZ，请确认 bluetooth.service 正在运行"));
                    }
                    return;
                }
                m_unavailableReported = false;
                if (!reply.arguments().isEmpty()) parseObjects(reply.arguments().at(0));
            });
}

void Bt::parseObjects(const QVariant& value) {
    ManagedObjects managed;
    if (!demarshalManaged(value, &managed)) return;

    QString adapterPath;
    QVariantMap adapterProps;
    for (auto it = managed.objects.cbegin(); it != managed.objects.cend(); ++it) {
        if (it->contains(QStringLiteral("org.bluez.Adapter1"))) {
            adapterPath = it.key();
            adapterProps = it->value(QStringLiteral("org.bluez.Adapter1"));
            break;
        }
    }

    const bool present = !adapterPath.isEmpty();
    const bool powered = adapterProps.value(QStringLiteral("Powered")).toBool();
    const bool discovering = adapterProps.value(QStringLiteral("Discovering")).toBool();
    const bool discoverable = adapterProps.value(QStringLiteral("Discoverable")).toBool();
    QString alias = adapterProps.value(QStringLiteral("Alias")).toString();
    if (alias.isEmpty()) alias = adapterProps.value(QStringLiteral("Name")).toString();
    const QString address = adapterProps.value(QStringLiteral("Address")).toString();

    QVector<Device> devices;
    QMap<QString, QString> paths;
    int hidden = 0;
    int serialHidden = 0;
    for (auto it = managed.objects.cbegin(); it != managed.objects.cend(); ++it) {
        if (!it->contains(QStringLiteral("org.bluez.Device1"))) continue;
        const QVariantMap p = it->value(QStringLiteral("org.bluez.Device1"));
        Device d;
        d.path = it.key();
        d.mac = p.value(QStringLiteral("Address")).toString().toUpper();
        if (d.mac.isEmpty()) continue;
        d.icon = p.value(QStringLiteral("Icon")).toString();
        d.connected = p.value(QStringLiteral("Connected")).toBool();
        d.paired = p.value(QStringLiteral("Paired")).toBool();
        d.trusted = p.value(QStringLiteral("Trusted")).toBool();
        d.blocked = p.value(QStringLiteral("Blocked")).toBool();
        const QVariant rssi = p.value(QStringLiteral("RSSI"));
        if (rssi.isValid()) {
            d.rssi = rssi.toInt();
            d.hasRssi = true;
        }
        d.name = displayNameFor(p.value(QStringLiteral("Name")).toString(),
                                p.value(QStringLiteral("Alias")).toString(), &d.named);
        d.serial = isSerialDevice(d.name, d.icon,
                                  p.value(QStringLiteral("UUIDs")).toStringList());
        if (!d.named && !d.connected && !d.paired) {
            ++hidden;
            continue;
        }
        // Paired/connected serial devices stay visible: they may be in use.
        if (d.serial && m_hideSerial && !d.connected && !d.paired) {
            ++serialHidden;
            continue;
        }
        devices.push_back(d);
        paths.insert(d.mac, d.path);
    }

    std::sort(devices.begin(), devices.end(), [](const Device& a, const Device& b) {
        if (a.connected != b.connected) return a.connected > b.connected;
        if (a.paired != b.paired) return a.paired > b.paired;
        if (a.hasRssi != b.hasRssi) return a.hasRssi > b.hasRssi;
        if (a.hasRssi && b.hasRssi && a.rssi != b.rssi) return a.rssi > b.rssi;
        return QString::localeAwareCompare(a.name, b.name) < 0;
    });

    QString sig = QStringLiteral("%1|%2|%3|%4|%5|%6|%7|")
                      .arg(present ? 1 : 0)
                      .arg(powered ? 1 : 0)
                      .arg(discovering ? 1 : 0)
                      .arg(discoverable ? 1 : 0)
                      .arg(alias)
                      .arg(address)
                      .arg(serialHidden);
    for (const Device& d : devices)
        sig += QStringLiteral("%1;%2;%3;%4;%5;%6;%7|")
                   .arg(d.mac, d.name)
                   .arg(d.connected ? 1 : 0)
                   .arg(d.paired ? 1 : 0)
                   .arg(d.rssi)
                   .arg(d.icon)
                   .arg(d.serial ? 1 : 0);

    const bool devicesDiffer = (devices.size() != m_devices.size()) ||
        (paths != m_devicePaths) || (sig != m_signature);

    m_adapterPath = adapterPath;
    m_alias = alias;
    m_address = address;
    m_present = present;
    m_powered = powered;
    m_discovering = discovering;
    m_discoverable = discoverable;
    m_devices = devices;
    m_devicePaths = paths;
    m_hidden = hidden;
    m_serialHidden = serialHidden;

    if (discovering) m_sawDiscovering = true;
    if (m_scanning && m_sawDiscovering && !discovering) finishScanNow();
    if (!powered && m_scanning) finishScanNow();

    if (!m_pendingConnect.isEmpty() && powered) {
        const QString pending = m_pendingConnect;
        m_pendingConnect.clear();
        QTimer::singleShot(300, this, [this, pending]() { connectDevice(pending); });
    }

    if (sig != m_signature) {
        m_signature = sig;
        emit stateChanged();
        emit devicesChanged();
    } else if (devicesDiffer) {
        emit devicesChanged();
    }
}

void Bt::finishScanNow() {
    if (!m_scanning) return;
    m_scanning = false;
    m_sawDiscovering = false;
    m_scanTimer.stop();
    emit scanFinished();
}

void Bt::setProperty(const QString& path, const QString& iface, const QString& prop,
                     const QVariant& value,
                     std::function<void(bool, const QString&)> done) {
    QDBusMessage msg = QDBusMessage::createMethodCall(
        QStringLiteral("org.bluez"), path,
        QStringLiteral("org.freedesktop.DBus.Properties"), QStringLiteral("Set"));
    msg << iface << prop << QVariant::fromValue(QDBusVariant(value));
    auto* watcher = new QDBusPendingCallWatcher(m_bus.asyncCall(msg, 10000), this);
    connect(watcher, &QDBusPendingCallWatcher::finished, this,
            [this, done](QDBusPendingCallWatcher* w) {
                const QDBusError err = w->error();
                w->deleteLater();
                if (err.isValid()) {
                    if (done) done(false, err.message());
                    return;
                }
                if (done) done(true, QString());
                refresh();
            });
}

void Bt::setPowered(bool on) {
    if (m_busy) return;
    if (!m_present || m_adapterPath.isEmpty()) {
        emit failed(QStringLiteral("未找到蓝牙适配器，正在请求管理员权限修复蓝牙服务"));
        startAdmin(QStringLiteral("restart"));
        return;
    }
    m_busy = true;
    emit busyChanged(true);
    setProperty(m_adapterPath, QStringLiteral("org.bluez.Adapter1"),
                QStringLiteral("Powered"), on, [this, on](bool ok, const QString& err) {
                    m_busy = false;
                    emit busyChanged(false);
                    if (ok) {
                        emit message(on ? QStringLiteral("蓝牙已开启")
                                        : QStringLiteral("蓝牙已关闭"));
                        if (on && m_scanAfterPower) {
                            m_scanAfterPower = false;
                            QTimer::singleShot(900, this, &Bt::startScan);
                        }
                        return;
                    }
                    const QString lower = err.toLower();
                    if (on && (lower.contains(QStringLiteral("rfkill")) ||
                               lower.contains(QStringLiteral("blocked")) ||
                               lower.contains(QStringLiteral("not authorized")) ||
                               lower.contains(QStringLiteral("failed")))) {
                        emit message(QStringLiteral("蓝牙被系统锁定，正在请求管理员授权解除…"));
                        startAdmin(QStringLiteral("power-on"));
                    } else {
                        emit failed(QStringLiteral("切换蓝牙失败：%1").arg(err));
                    }
                });
}

void Bt::setDiscoverable(bool on) {
    if (!m_present || m_adapterPath.isEmpty()) return;
    setProperty(m_adapterPath, QStringLiteral("org.bluez.Adapter1"),
                QStringLiteral("Discoverable"), on,
                [this, on](bool ok, const QString& err) {
                    if (ok)
                        emit message(on ? QStringLiteral("已允许附近设备发现本机")
                                        : QStringLiteral("已关闭可发现模式"));
                    else
                        emit failed(QStringLiteral("设置可发现失败：%1").arg(err));
                });
}

void Bt::startScan() {
    if (m_scanning) return;
    if (!m_present || m_adapterPath.isEmpty()) {
        emit failed(QStringLiteral("蓝牙适配器不可用，请先在“修复”中启动蓝牙服务"));
        return;
    }
    if (!m_powered) {
        m_scanAfterPower = true;
        setPowered(true);
        return;
    }

    m_scanning = true;
    m_sawDiscovering = false;
    m_scanElapsed.start();
    m_scanTimer.start(15000);
    emit scanStarted();

    QVariantMap filter;
    filter.insert(QStringLiteral("Transport"), QStringLiteral("auto"));
    filter.insert(QStringLiteral("DuplicateData"), false);
    filter.insert(QStringLiteral("RSSI"), -100);
    QDBusMessage filterMsg = QDBusMessage::createMethodCall(
        QStringLiteral("org.bluez"), m_adapterPath,
        QStringLiteral("org.bluez.Adapter1"), QStringLiteral("SetDiscoveryFilter"));
    filterMsg << filter;
    auto* fw = new QDBusPendingCallWatcher(m_bus.asyncCall(filterMsg, 5000), this);
    connect(fw, &QDBusPendingCallWatcher::finished, this,
            [this](QDBusPendingCallWatcher* w) {
                w->deleteLater();
                QDBusMessage start = QDBusMessage::createMethodCall(
                    QStringLiteral("org.bluez"), m_adapterPath,
                    QStringLiteral("org.bluez.Adapter1"), QStringLiteral("StartDiscovery"));
                auto* sw = new QDBusPendingCallWatcher(m_bus.asyncCall(start, 10000), this);
                connect(sw, &QDBusPendingCallWatcher::finished, this,
                        [this](QDBusPendingCallWatcher* w2) {
                            const QDBusError err = w2->error();
                            w2->deleteLater();
                            if (err.isValid() &&
                                !err.name().contains(QStringLiteral("InProgress"))) {
                                emit failed(QStringLiteral("扫描失败：%1").arg(err.message()));
                                finishScanNow();
                            }
                        });
            });
}

void Bt::stopScan() {
    if (!m_scanning) return;
    if (m_present && !m_adapterPath.isEmpty()) {
        QDBusMessage stop = QDBusMessage::createMethodCall(
            QStringLiteral("org.bluez"), m_adapterPath,
            QStringLiteral("org.bluez.Adapter1"), QStringLiteral("StopDiscovery"));
        m_bus.asyncCall(stop, 5000);
    }
    QTimer::singleShot(1200, this, [this]() {
        if (m_scanning) finishScanNow();
    });
}

QString Bt::pathForMac(const QString& mac) const {
    return m_devicePaths.value(mac.toUpper());
}

Device Bt::deviceForMac(const QString& mac) const {
    const QString key = mac.toUpper();
    for (const Device& d : m_devices)
        if (d.mac == key) return d;
    return Device();
}

void Bt::callDevice(const QString& mac, const QString& method, int timeoutMs,
                    std::function<void(bool, const QString&, const QString&)> done) {
    const QString path = pathForMac(mac);
    if (path.isEmpty()) {
        if (done) done(false, QStringLiteral("org.bluez.Error.DoesNotExist"),
                       QStringLiteral("设备不在当前适配器中"));
        return;
    }
    QDBusMessage msg = QDBusMessage::createMethodCall(
        QStringLiteral("org.bluez"), path, QStringLiteral("org.bluez.Device1"), method);
    auto* watcher = new QDBusPendingCallWatcher(m_bus.asyncCall(msg, timeoutMs), this);
    connect(watcher, &QDBusPendingCallWatcher::finished, this,
            [done](QDBusPendingCallWatcher* w) {
                const QDBusError err = w->error();
                w->deleteLater();
                if (err.isValid())
                    done(false, err.name(), err.message());
                else
                    done(true, QString(), QString());
            });
}

void Bt::setTrusted(const QString& path, bool trusted) {
    setProperty(path, QStringLiteral("org.bluez.Device1"),
                QStringLiteral("Trusted"), trusted, nullptr);
}

void Bt::connectDevice(const QString& mac) {
    const Device d = deviceForMac(mac);
    if (!d.path.isEmpty()) {
        if (!m_present) {
            emit failed(QStringLiteral("蓝牙适配器不可用"));
            return;
        }
        if (!m_powered) {
            m_pendingConnect = mac;
            setPowered(true);
            return;
        }
        emit message(QStringLiteral("正在连接 %1…").arg(d.name));
        callDevice(mac, QStringLiteral("Connect"), 30000,
                   [this, mac](bool ok, const QString& name, const QString& err) {
                       if (ok) {
                           m_pairAttempted.remove(mac);
                           emit message(QStringLiteral("已连接"));
                           refresh();
                           return;
                       }
                       if (name.contains(QStringLiteral("AlreadyConnected"))) {
                           emit message(QStringLiteral("设备已连接"));
                           return;
                       }
                       if (name.contains(QStringLiteral("NotReady")) ||
                           name.contains(QStringLiteral("NotAvailable")) ||
                           name.contains(QStringLiteral("Failed")))
                           pairThenConnect(mac);
                       else
                           emit failed(QStringLiteral("连接失败：%1").arg(err));
                   });
        return;
    }
    emit failed(QStringLiteral("设备已离线，请重新扫描"));
}

void Bt::pairThenConnect(const QString& mac) {
    if (m_pairAttempted.contains(mac)) {
        emit failed(QStringLiteral("连接失败：设备未就绪，请确认它处于配对模式"));
        return;
    }
    m_pairAttempted.insert(mac);
    const Device d = deviceForMac(mac);
    emit message(QStringLiteral("正在与 %1 配对…").arg(d.name));
    callDevice(mac, QStringLiteral("Pair"), 45000,
               [this, mac](bool ok, const QString& name, const QString& err) {
                   const bool already = name.contains(QStringLiteral("AlreadyExists"));
                   if (!ok && !already) {
                       m_pairAttempted.remove(mac);
                       emit failed(QStringLiteral("配对失败：%1").arg(err));
                       return;
                   }
                   const QString path = pathForMac(mac);
                   if (!path.isEmpty()) setTrusted(path, true);
                   QTimer::singleShot(450, this, [this, mac]() {
                       emit message(QStringLiteral("正在建立连接…"));
                       callDevice(mac, QStringLiteral("Connect"), 30000,
                                  [this, mac](bool cok, const QString& cname,
                                              const QString& cerr) {
                                      if (cok || cname.contains(QStringLiteral("AlreadyConnected"))) {
                                          m_pairAttempted.remove(mac);
                                          emit message(QStringLiteral("连接成功"));
                                          refresh();
                                      } else {
                                          emit failed(QStringLiteral("连接失败：%1").arg(cerr));
                                      }
                                  });
                   });
               });
}

void Bt::pairDevice(const QString& mac) {
    if (!m_powered) {
        emit failed(QStringLiteral("请先打开蓝牙"));
        return;
    }
    const Device d = deviceForMac(mac);
    emit message(QStringLiteral("正在与 %1 配对…").arg(d.name));
    callDevice(mac, QStringLiteral("Pair"), 45000,
               [this, mac](bool ok, const QString& name, const QString& err) {
                   if (ok || name.contains(QStringLiteral("AlreadyExists"))) {
                       const QString path = pathForMac(mac);
                       if (!path.isEmpty()) setTrusted(path, true);
                       emit message(QStringLiteral("配对完成"));
                       refresh();
                   } else {
                       emit failed(QStringLiteral("配对失败：%1").arg(err));
                   }
               });
}

void Bt::disconnectDevice(const QString& mac) {
    emit message(QStringLiteral("正在断开…"));
    callDevice(mac, QStringLiteral("Disconnect"), 15000,
               [this](bool ok, const QString& name, const QString& err) {
                   if (ok || name.contains(QStringLiteral("NotConnected")))
                       emit message(QStringLiteral("已断开连接"));
                   else
                       emit failed(QStringLiteral("断开失败：%1").arg(err));
                   refresh();
               });
}

void Bt::toggleConnection(const QString& mac) {
    const Device d = deviceForMac(mac);
    if (d.connected) disconnectDevice(mac);
    else connectDevice(mac);
}

void Bt::removeDevice(const QString& mac) {
    const QString path = pathForMac(mac);
    if (path.isEmpty() || m_adapterPath.isEmpty()) return;
    QDBusMessage msg = QDBusMessage::createMethodCall(
        QStringLiteral("org.bluez"), m_adapterPath,
        QStringLiteral("org.bluez.Adapter1"), QStringLiteral("RemoveDevice"));
    msg << QVariant::fromValue(QDBusObjectPath(path));
    auto* watcher = new QDBusPendingCallWatcher(m_bus.asyncCall(msg, 10000), this);
    connect(watcher, &QDBusPendingCallWatcher::finished, this,
            [this](QDBusPendingCallWatcher* w) {
                const QDBusError err = w->error();
                w->deleteLater();
                if (err.isValid())
                    emit failed(QStringLiteral("移除失败：%1").arg(err.message()));
                else
                    emit message(QStringLiteral("已移除设备并删除配对信息"));
                refresh();
            });
}

void Bt::setHideSerialDevices(bool hide) {
    if (m_hideSerial == hide) return;
    m_hideSerial = hide;
    // Rebuild immediately even if the 1s poll has nothing else to report.
    m_signature.clear();
    refresh();
}

void Bt::startAdmin(const QString& action) {
    const QString helper = QString::fromLatin1(kAdminHelper);
    if (!QFile::exists(helper)) {
        emit failed(QStringLiteral("未找到管理员辅助脚本，请重新安装插件"));
        return;
    }

    // Fast path: a sudoers rule may allow this exact root-owned helper
    // without a password.  The GUI itself never runs as root.
    QProcess sudo;
    sudo.start(QStringLiteral("sudo"),
               {QStringLiteral("-n"), helper, action});
    const bool finished = sudo.waitForStarted(1500) && sudo.waitForFinished(8000);
    if (finished && sudo.exitStatus() == QProcess::NormalExit && sudo.exitCode() == 0) {
        emit message(QStringLiteral("已通过 sudo 完成蓝牙操作"));
        refresh();
        return;
    }
    if (sudo.state() != QProcess::NotRunning) sudo.kill();

    if (!QProcess::startDetached(QStringLiteral("pkexec"), {helper, action})) {
        emit failed(QStringLiteral("sudo 未授权，且无法启动 pkexec；请检查 /etc/sudoers.d/bluetooth-panel-sweetger"));
        return;
    }
    emit message(QStringLiteral("sudo 未授权，已请求管理员密码"));
}

// ---------------------------------------------------------------------------
// Panel
// ---------------------------------------------------------------------------

static const int SHADOW = 20;
static const int PANEL_W = 382;
static const int PANEL_H = 660;

class Panel : public QWidget {
    Q_OBJECT
public:
    explicit Panel(Bt* bt, QWidget* parent = nullptr) : QWidget(parent), m_bt(bt) {
        setWindowFlags(Qt::FramelessWindowHint | Qt::Tool | Qt::WindowStaysOnTopHint);
        setAttribute(Qt::WA_TranslucentBackground);
        setFixedSize(PANEL_W + SHADOW * 2, PANEL_H + SHADOW * 2);
        setFocusPolicy(Qt::StrongFocus);

        m_anim.setInterval(16);
        connect(&m_anim, &QTimer::timeout, this, [this]() {
            bool need = false;
            const qreal target = m_on ? 1.0 : 0.0;
            if (std::abs(m_toggleT - target) > 0.01) {
                m_toggleT += (target - m_toggleT) * 0.25;
                if (std::abs(m_toggleT - target) < 0.01) m_toggleT = target;
                need = true;
            }
            if (m_scanning) {
                m_spinner += 7.0;
                need = true;
            }
            if (m_toastUntil > QDateTime::currentMSecsSinceEpoch()) need = true;
            if (need) update();
            else m_anim.stop();
        });

        if (m_bt) {
            connect(m_bt, &Bt::stateChanged, this, [this]() {
                m_known = m_bt->present();
                m_on = m_bt->powered();
                m_scanning = m_bt->scanning();
                m_serialHidden = m_bt->serialHidden();
                m_alias = m_bt->adapterAlias();
                if (!m_scanned && m_on) {
                    m_scanned = true;
                    QTimer::singleShot(300, m_bt, &Bt::startScan);
                }
                if (!m_on) m_scanned = false;
                update();
            });
            connect(m_bt, &Bt::devicesChanged, this, [this]() {
                m_devices = m_bt->devices();
                m_hidden = m_bt->hidden();
                m_serialHidden = m_bt->serialHidden();
                const int maxScroll = std::max(0, (int)m_devices.size() - 3);
                if (m_scroll > maxScroll) m_scroll = maxScroll;
                update();
            });
            connect(m_bt, &Bt::scanStarted, this, [this]() {
                m_scanning = true;
                m_scroll = 0;
                m_scanElapsed.start();
                m_anim.start();
                update();
            });
            connect(m_bt, &Bt::scanFinished, this, [this]() {
                m_scanning = false;
                m_devices = m_bt->devices();
                m_hidden = m_bt->hidden();
                m_serialHidden = m_bt->serialHidden();
                m_anim.start();
                update();
            });
            connect(m_bt, &Bt::busyChanged, this, [this](bool busy) {
                m_busy = busy;
                m_anim.start();
                update();
            });
            connect(m_bt, &Bt::message, this, &Panel::showToast);
            connect(m_bt, &Bt::failed, this, &Panel::showToast);
        }
    }

    void showPanel() {
        if (!m_bt) {
            show();
            return;
        }
        QScreen* screen = QGuiApplication::screenAt(QCursor::pos());
        if (!screen) screen = QGuiApplication::primaryScreen();
        const QRect g = screen->availableGeometry();
        move(g.right() - width() - 10, g.bottom() - height() - 10);
        show();
        raise();
        activateWindow();
        m_suppressUntil = QDateTime::currentMSecsSinceEpoch() + 300;
        m_anim.start();
        if (m_on && !m_scanned && !m_scanning) {
            m_scanned = true;
            QTimer::singleShot(250, m_bt, &Bt::startScan);
        }
    }

    void togglePanel() {
        if (isVisible()) hide();
        else showPanel();
    }

    void setDemo(bool on, const QVector<Device>& devices, int hidden,
                 int serialHidden = 0) {
        m_on = on;
        m_known = true;
        m_toggleT = on ? 1.0 : 0.0;
        m_devices = devices;
        m_hidden = hidden;
        m_serialHidden = serialHidden;
        m_alias = QStringLiteral("elio-sweetiger");
        update();
    }

    void renderPreview(const QString& path) {
        resize(PANEL_W + SHADOW * 2, PANEL_H + SHADOW * 2);
        QPixmap pm(size());
        pm.fill(Qt::transparent);
        render(&pm);
        pm.save(path);
    }

protected:
    void paintEvent(QPaintEvent*) override {
        buildHits();
        QPainter p(this);
        p.setRenderHint(QPainter::Antialiasing, true);
        p.setRenderHint(QPainter::TextAntialiasing, true);
        p.setRenderHint(QPainter::SmoothPixmapTransform, true);

        for (int i = 10; i >= 1; --i) {
            p.setPen(Qt::NoPen);
            p.setBrush(QColor(0, 0, 0, 3 + (10 - i)));
            p.drawRoundedRect(QRectF(SHADOW - i, SHADOW - i + 3,
                                     PANEL_W + i * 2, PANEL_H + i * 2),
                              14 + i, 14 + i);
        }

        const QRectF panel(SHADOW, SHADOW, PANEL_W, PANEL_H);
        p.setBrush(QColor(248, 248, 248));
        p.setPen(QPen(QColor(218, 218, 218), 1));
        p.drawRoundedRect(panel, 14, 14);

        drawHeader(p);
        drawHero(p);
        drawSection(p);
        drawDevices(p);
        drawActions(p);
        drawFooter(p);
        drawToast(p);
    }

    void mouseMoveEvent(QMouseEvent* e) override {
        const int hover = hitTest(e->position());
        if (hover != m_hover) {
            m_hover = hover;
            update();
        }
    }

    void leaveEvent(QEvent*) override {
        if (m_hover != -1) {
            m_hover = -1;
            update();
        }
    }

    void mousePressEvent(QMouseEvent* e) override {
        if (e->button() != Qt::LeftButton) return;
        const Hit h = hitAt(e->position());
        switch (h.id) {
        case HIT_TOGGLE:
            if (!m_bt || m_busy) break;
            if (!m_known) runRepair();
            else m_bt->setPowered(!m_on);
            break;
        case HIT_SCAN:
            if (m_bt && !m_scanning) m_bt->startScan();
            break;
        case HIT_DEVICE:
            if (m_bt && h.index >= 0 && h.index < m_devices.size()) {
                const Device& d = m_devices[h.index];
                if (!d.connected) m_bt->connectDevice(d.mac);
            }
            break;
        case HIT_PAIR:
            if (m_bt && h.index >= 0 && h.index < m_devices.size()) {
                const Device& d = m_devices[h.index];
                if (d.connected) m_bt->disconnectDevice(d.mac);
                else m_bt->connectDevice(d.mac);
            }
            break;
        case HIT_ADD:
            if (m_bt && !m_scanning) m_bt->startScan();
            showToast(QStringLiteral("正在扫描，点击设备右侧按钮进行配对"));
            break;
        case HIT_SEND:
            if (!launchDetached(QStringLiteral("bluetooth-sendto")))
                showToast(QStringLiteral("未找到 bluetooth-sendto，请安装 bluez-tools"));
            break;
        case HIT_SETTINGS:
            hide();
            if (!openSystemBluetoothSettings())
                showToast(QStringLiteral("未找到系统蓝牙设置，请使用 bluetoothctl"));
            break;
        case HIT_REPAIR:
            runRepair();
            break;
        case HIT_AUTOSTART:
            writeAutostart(!autostartEnabled());
            showToast(autostartEnabled() ? QStringLiteral("已设为开机自启动")
                                         : QStringLiteral("已取消开机自启动"));
            update();
            break;
        default:
            break;
        }
    }

    void contextMenuEvent(QContextMenuEvent* e) override {
        if (!m_bt) return;
        const Hit h = hitAt(e->pos());
        if (h.id != HIT_DEVICE && h.id != HIT_PAIR) return;
        if (h.index < 0 || h.index >= m_devices.size()) return;
        const Device d = m_devices[h.index];

        m_menuOpen = true;
        QMenu menu(this);
        QAction* conn = menu.addAction(d.connected ? QStringLiteral("断开连接")
                                                   : QStringLiteral("连接"));
        QAction* pair = menu.addAction(d.paired ? QStringLiteral("重新配对")
                                                : QStringLiteral("配对"));
        menu.addSeparator();
        QAction* forget = menu.addAction(QStringLiteral("忽略此设备（删除配对）"));
        QAction* chosen = menu.exec(e->globalPos());
        if (chosen == conn) m_bt->toggleConnection(d.mac);
        else if (chosen == pair) m_bt->pairDevice(d.mac);
        else if (chosen == forget) {
            if (QMessageBox::question(this, QStringLiteral("移除设备"),
                                      QStringLiteral("确定要移除 “%1” 并删除它的配对信息吗？")
                                          .arg(d.name),
                                      QMessageBox::Yes | QMessageBox::No,
                                      QMessageBox::No) == QMessageBox::Yes)
                m_bt->removeDevice(d.mac);
        }
        m_menuOpen = false;
    }

    void wheelEvent(QWheelEvent* e) override {
        if (m_devices.size() <= 3) return;
        const int delta = e->angleDelta().y();
        if (delta == 0) return;
        m_scroll += (delta < 0) ? 1 : -1;
        m_scroll = std::max(0, std::min(m_scroll, (int)m_devices.size() - 3));
        update();
    }

    void keyPressEvent(QKeyEvent* e) override {
        if (e->key() == Qt::Key_Escape) hide();
        else QWidget::keyPressEvent(e);
    }

    bool event(QEvent* e) override {
        if (e->type() == QEvent::WindowDeactivate && isVisible() && m_bt && !m_menuOpen &&
            QDateTime::currentMSecsSinceEpoch() > m_suppressUntil) {
            hide();
        }
        return QWidget::event(e);
    }

private:
    enum HitId {
        HIT_NONE = 0, HIT_TOGGLE, HIT_SCAN, HIT_DEVICE, HIT_PAIR,
        HIT_ADD, HIT_SEND, HIT_SETTINGS, HIT_REPAIR, HIT_AUTOSTART
    };
    struct Hit {
        QRectF r;
        int id = HIT_NONE;
        int index = -1;
    };

    static QRectF rr(qreal x, qreal y, qreal w, qreal h) { return QRectF(x, y, w, h); }

    void addHit(const QRectF& r, int id, int index = -1) {
        m_hits.push_back({r, id, index});
    }

    int visibleRows() const {
        int rows = (int)m_devices.size() - m_scroll;
        if (rows > 3) rows = 3;
        if (rows < 0) rows = 0;
        if (!m_on) rows = 0;
        if (m_scanning && m_devices.isEmpty()) rows = 0;
        return rows;
    }

    void buildHits() {
        m_hits.clear();
        addHit(rr(SHADOW + 318, SHADOW + 28, 46, 26), HIT_TOGGLE);
        addHit(rr(SHADOW + 298, SHADOW + 193, 68, 24), HIT_SCAN);
        const int rows = visibleRows();
        for (int i = 0; i < rows; ++i) {
            const qreal y = SHADOW + 236 + 6 + i * 64;
            addHit(rr(SHADOW + 17, y, 348, 64), HIT_DEVICE, m_scroll + i);
            addHit(rr(SHADOW + 296, y + 19, 54, 26), HIT_PAIR, m_scroll + i);
        }
        addHit(rr(SHADOW + 16, SHADOW + 508, 110, 64), HIT_ADD);
        addHit(rr(SHADOW + 136, SHADOW + 508, 110, 64), HIT_SEND);
        addHit(rr(SHADOW + 256, SHADOW + 508, 110, 64), HIT_SETTINGS);
        addHit(rr(SHADOW + 252, SHADOW + 623, 40, 20), HIT_REPAIR);
        addHit(rr(SHADOW + 296, SHADOW + 623, 72, 20), HIT_AUTOSTART);
    }

    int hitTest(const QPointF& pos) {
        for (int i = (int)m_hits.size() - 1; i >= 0; --i)
            if (m_hits[i].r.contains(pos)) return i;
        return -1;
    }

    Hit hitAt(const QPointF& pos) {
        const int idx = hitTest(pos);
        if (idx < 0) return {};
        return m_hits[idx];
    }

    void drawText(QPainter& p, const QString& s, const QRectF& r, int px, const QColor& c,
                  QFont::Weight weight = QFont::Normal,
                  int align = Qt::AlignLeft | Qt::AlignVCenter) {
        QFont f(fontFamily());
        f.setPixelSize(px);
        f.setWeight(weight);
        p.setFont(f);
        p.setPen(c);
        const QString elided = p.fontMetrics().elidedText(s, Qt::ElideRight, int(r.width()));
        p.drawText(r, align, elided);
    }

    void drawRune(QPainter& p, const QRectF& r, const QColor& c, qreal width = 2.2) {
        const qreal cx = r.center().x();
        const qreal top = r.top() + r.height() * 0.16;
        const qreal bot = r.bottom() - r.height() * 0.16;
        const qreal left = r.left() + r.width() * 0.24;
        const qreal right = r.right() - r.width() * 0.24;
        QPainterPath path;
        path.moveTo(cx, top);
        path.lineTo(right, top + (bot - top) * 0.30);
        path.lineTo(left, top + (bot - top) * 0.70);
        path.lineTo(cx, bot);
        path.lineTo(right, top + (bot - top) * 0.70);
        path.lineTo(left, top + (bot - top) * 0.30);
        path.lineTo(cx, top);
        p.setPen(QPen(c, width, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
        p.setBrush(Qt::NoBrush);
        p.drawPath(path);
    }

    void drawPlus(QPainter& p, const QRectF& r, const QColor& c) {
        p.setPen(QPen(c, 2.2, Qt::SolidLine, Qt::RoundCap));
        p.drawLine(QPointF(r.center().x(), r.top()), QPointF(r.center().x(), r.bottom()));
        p.drawLine(QPointF(r.left(), r.center().y()), QPointF(r.right(), r.center().y()));
    }

    void drawSend(QPainter& p, const QRectF& r, const QColor& c) {
        QPainterPath path;
        path.moveTo(r.left() + r.width() * 0.10, r.center().y() - r.height() * 0.12);
        path.lineTo(r.right() - r.width() * 0.10, r.center().y());
        path.lineTo(r.left() + r.width() * 0.10, r.center().y() + r.height() * 0.22);
        path.lineTo(r.left() + r.width() * 0.22, r.center().y());
        path.closeSubpath();
        p.setPen(Qt::NoPen);
        p.setBrush(c);
        p.drawPath(path);
    }

    void drawGear(QPainter& p, const QRectF& r, const QColor& c) {
        p.setPen(QPen(c, 1.8, Qt::SolidLine, Qt::RoundCap));
        p.setBrush(Qt::NoBrush);
        const QPointF center = r.center();
        const qreal rad = r.width() * 0.28;
        p.drawEllipse(center, rad, rad);
        p.drawEllipse(center, rad * 0.42, rad * 0.42);
        for (int i = 0; i < 8; ++i) {
            const qreal a = i * M_PI / 4.0;
            p.drawLine(QPointF(center.x() + std::cos(a) * rad, center.y() + std::sin(a) * rad),
                       QPointF(center.x() + std::cos(a) * (rad + 4),
                               center.y() + std::sin(a) * (rad + 4)));
        }
    }

    void drawDeviceGlyph(QPainter& p, const QRectF& r, const QString& name,
                         const QString& icon) {
        const QColor c(0, 103, 192);
        const QString n = name.toLower();
        const QString ic = icon.toLower();
        p.setPen(QPen(c, 1.8, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
        p.setBrush(Qt::NoBrush);
        const bool mouse = ic.contains(QStringLiteral("mouse")) ||
                           n.contains(QStringLiteral("mouse")) ||
                           n.contains(QStringLiteral("鼠标"));
        const bool watch = ic.contains(QStringLiteral("watch")) ||
                           n.contains(QStringLiteral("watch")) || n.contains(QStringLiteral("fit")) ||
                           n.contains(QStringLiteral("band")) || n.contains(QStringLiteral("手表"));
        const bool phone = ic.contains(QStringLiteral("phone")) ||
                           n.contains(QStringLiteral("phone")) ||
                           n.contains(QStringLiteral("redmi")) ||
                           n.contains(QStringLiteral("huawei")) ||
                           n.contains(QStringLiteral("honor")) ||
                           n.contains(QStringLiteral("手机"));
        const bool head = ic.contains(QStringLiteral("headset")) ||
                          ic.contains(QStringLiteral("headphone")) ||
                          n.contains(QStringLiteral("head")) ||
                          n.contains(QStringLiteral("buds")) ||
                          n.contains(QStringLiteral("airpod")) ||
                          n.contains(QStringLiteral("tws")) ||
                          n.contains(QStringLiteral("耳机"));
        const bool game = ic.contains(QStringLiteral("gaming")) ||
                          n.contains(QStringLiteral("xbox")) ||
                          n.contains(QStringLiteral("game")) ||
                          n.contains(QStringLiteral("controller")) ||
                          n.contains(QStringLiteral("手柄"));
        if (mouse) {
            p.drawRoundedRect(QRectF(r.center().x() - 5, r.top() + 4, 10, 18), 5, 5);
            p.drawLine(QPointF(r.center().x(), r.top() + 6),
                       QPointF(r.center().x(), r.top() + 12));
        } else if (watch) {
            p.drawRoundedRect(QRectF(r.center().x() - 7, r.center().y() - 8, 14, 16), 4, 4);
            p.drawLine(QPointF(r.center().x() - 4, r.top() + 4),
                       QPointF(r.center().x() + 4, r.top() + 4));
            p.drawLine(QPointF(r.center().x() - 4, r.bottom() - 4),
                       QPointF(r.center().x() + 4, r.bottom() - 4));
        } else if (phone) {
            p.drawRoundedRect(QRectF(r.center().x() - 6, r.top() + 3, 12, 20), 3, 3);
            p.drawLine(QPointF(r.center().x() - 2, r.bottom() - 5),
                       QPointF(r.center().x() + 2, r.bottom() - 5));
        } else if (head) {
            p.drawArc(QRectF(r.center().x() - 9, r.top() + 3, 18, 18), 0, 180 * 16);
            p.drawRoundedRect(QRectF(r.center().x() - 10, r.center().y() + 2, 4, 9), 2, 2);
            p.drawRoundedRect(QRectF(r.center().x() + 6, r.center().y() + 2, 4, 9), 2, 2);
        } else if (game) {
            p.drawRoundedRect(QRectF(r.center().x() - 10, r.center().y() - 6, 20, 12), 5, 5);
            p.drawEllipse(QPointF(r.center().x() - 4, r.center().y()), 1.5, 1.5);
            p.drawEllipse(QPointF(r.center().x() + 4, r.center().y()), 1.5, 1.5);
        } else {
            drawRune(p, r, c, 1.8);
        }
    }

    void drawHeader(QPainter& p) {
        const QRectF icon(SHADOW + 18, SHADOW + 20, 40, 40);
        p.setPen(Qt::NoPen);
        p.setBrush(m_known ? QColor(0, 103, 192) : QColor(150, 150, 150));
        p.drawRoundedRect(icon, 12, 12);
        drawRune(p, icon.adjusted(9, 9, -9, -9), Qt::white, 2.0);

        drawText(p, QStringLiteral("蓝牙"), rr(SHADOW + 72, SHADOW + 17, 200, 26), 22,
                 QColor(24, 24, 24), QFont::Bold);
        QString sub;
        if (m_busy) sub = QStringLiteral("正在切换…");
        else if (!m_known) sub = QStringLiteral("蓝牙不可用 · 点击右侧修复");
        else if (m_on) sub = QStringLiteral("已开启 · %1").arg(m_alias);
        else sub = QStringLiteral("已关闭");
        drawText(p, sub, rr(SHADOW + 72, SHADOW + 45, 230, 18), 11, QColor(100, 100, 100));

        const QRectF toggle(SHADOW + 318, SHADOW + 28, 46, 26);
        p.setPen(Qt::NoPen);
        const int r = m_known ? 198 : 220;
        p.setBrush(QColor(r - (int)((r - 0) * m_toggleT),
                          r - (int)((r - 103) * m_toggleT),
                          r - (int)((r - 192) * m_toggleT)));
        p.drawRoundedRect(toggle, 13, 13);
        const qreal kd = toggle.height() - 6;
        const qreal kx = toggle.x() + 3 + m_toggleT * (toggle.width() - kd - 6);
        p.setBrush(QColor(0, 0, 0, 28));
        p.drawEllipse(QRectF(kx - 1, toggle.y() + 4, kd + 2, kd + 2));
        p.setBrush(Qt::white);
        p.drawEllipse(QRectF(kx, toggle.y() + 3, kd, kd));
        if (m_busy) {
            p.setPen(QPen(QColor(0, 103, 192), 2));
            p.setBrush(Qt::NoBrush);
            const QRectF sp(kx + 5, toggle.y() + 8, kd - 10, kd - 10);
            p.drawArc(sp, (int)(m_spinner * 16), 240 * 16);
        }
    }

    void drawHero(QPainter& p) {
        const QRectF r(SHADOW + 16, SHADOW + 86, 350, 92);
        const bool on = m_busy ? !m_on : m_on;
        QPainterPath path;
        path.addRoundedRect(r, 14, 14);
        if (on) {
            QLinearGradient g(r.topLeft(), r.bottomRight());
            g.setColorAt(0, QColor(234, 243, 255));
            g.setColorAt(1, QColor(249, 252, 255));
            p.fillPath(path, g);
            p.setPen(QPen(QColor(211, 229, 250), 1));
        } else {
            p.fillPath(path, QColor(245, 245, 245));
            p.setPen(QPen(QColor(232, 232, 232), 1));
        }
        p.drawPath(path);

        p.setPen(Qt::NoPen);
        p.setBrush(on ? QColor(0, 103, 192, 28) : QColor(235, 235, 235));
        p.drawEllipse(QRectF(r.x() + 16, r.y() + 18, 36, 36));
        drawRune(p, QRectF(r.x() + 22, r.y() + 24, 24, 24),
                 on ? QColor(0, 103, 192) : QColor(100, 100, 100), 1.8);
        p.setOpacity(0.10);
        drawRune(p, QRectF(r.right() - 80, r.y() + 6, 70, 80), QColor(0, 103, 192), 2.2);
        p.setOpacity(1.0);

        const QString title = m_busy ? QStringLiteral("正在切换蓝牙…")
                                     : (!m_known ? QStringLiteral("蓝牙适配器不可用")
                                                 : (m_on ? QStringLiteral("蓝牙已开启")
                                                         : QStringLiteral("蓝牙已关闭")));
        QString sub;
        if (m_busy) sub = QStringLiteral("请稍候");
        else if (!m_known) sub = QStringLiteral("请检查蓝牙硬件或点击底部“修复”");
        else if (m_on) sub = QStringLiteral("本机：%1").arg(m_alias);
        else sub = QStringLiteral("打开开关以连接耳机、鼠标或手柄");
        drawText(p, title, QRectF(r.x() + 62, r.y() + 16, r.width() - 140, 24), 16,
                 on ? QColor(24, 24, 24) : QColor(90, 90, 90), QFont::DemiBold);
        drawText(p, sub, QRectF(r.x() + 62, r.y() + 44, r.width() - 130, 22), 11,
                 QColor(100, 100, 100));
    }

    void drawSection(QPainter& p) {
        drawText(p, QStringLiteral("附近设备"), rr(SHADOW + 20, SHADOW + 196, 160, 22), 14,
                 QColor(24, 24, 24), QFont::DemiBold);
        QString sub;
        if (!m_on) sub = QStringLiteral("打开蓝牙后查看附近设备");
        else if (m_scanning)
            sub = QStringLiteral("正在扫描附近设备… %1s").arg(m_scanElapsed.elapsed() / 1000);
        else if (m_serialHidden > 0 && m_hidden > 0)
            sub = QStringLiteral("已过滤 %1 个串口 · %2 个未命名")
                      .arg(m_serialHidden).arg(m_hidden);
        else if (m_serialHidden > 0)
            sub = QStringLiteral("已过滤 %1 个蓝牙串口设备").arg(m_serialHidden);
        else if (m_hidden > 0)
            sub = QStringLiteral("已过滤 %1 个未命名设备").arg(m_hidden);
        else if (m_devices.isEmpty()) sub = QStringLiteral("确保设备处于配对模式");
        else if (m_devices.size() > 3)
            sub = QStringLiteral("共 %1 个设备 · 滚轮查看更多").arg(m_devices.size());
        else sub = QStringLiteral("点击设备右侧按钮完成连接");
        drawText(p, sub, rr(SHADOW + 20, SHADOW + 216, 300, 18), 10.5, QColor(100, 100, 100));

        const QColor scanColor = (m_on && !m_scanning) ? QColor(0, 103, 192)
                                                       : QColor(170, 170, 170);
        p.setPen(QPen(scanColor, 1.6, Qt::SolidLine, Qt::RoundCap));
        p.setBrush(Qt::NoBrush);
        const QRectF ico(SHADOW + 298, SHADOW + 195, 16, 16);
        p.drawArc(ico, 30 * 16, 300 * 16);
        p.drawLine(QPointF(ico.right() - 2, ico.top() + 2),
                   QPointF(ico.right() + 2, ico.top() + 6));
        drawText(p, m_scanning ? QStringLiteral("扫描中") : QStringLiteral("刷新"),
                 rr(SHADOW + 318, SHADOW + 193, 48, 22), 11, scanColor);
    }

    void drawDevices(QPainter& p) {
        const int rows = visibleRows();
        const qreal ch = rows > 0 ? rows * 64.0 + 12.0 : 150.0;
        const QRectF card(SHADOW + 16, SHADOW + 236, 350, ch);
        p.setPen(QPen(QColor(229, 229, 229), 1));
        p.setBrush(Qt::white);
        p.drawRoundedRect(card, 14, 14);

        if (rows > 0) {
            for (int i = 0; i < rows; ++i) {
                const Device& d = m_devices[m_scroll + i];
                const qreal y = card.y() + 6 + i * 64;
                bool hover = false;
                if (m_hover >= 0 && m_hover < (int)m_hits.size()) {
                    const Hit& h = m_hits[m_hover];
                    hover = (h.id == HIT_DEVICE || h.id == HIT_PAIR) &&
                            h.index == m_scroll + i;
                }
                if (hover) {
                    p.setPen(Qt::NoPen);
                    p.setBrush(QColor(247, 247, 247));
                    p.drawRoundedRect(QRectF(card.x() + 4, y + 2, card.width() - 8, 60), 10, 10);
                }
                p.setPen(Qt::NoPen);
                p.setBrush(QColor(232, 241, 251));
                p.drawEllipse(QRectF(card.x() + 12, y + 15, 34, 34));
                drawDeviceGlyph(p, QRectF(card.x() + 20, y + 23, 18, 18), d.name, d.icon);

                drawText(p, d.name, QRectF(card.x() + 56, y + 11, card.width() - 140, 22), 13,
                         QColor(24, 24, 24), QFont::DemiBold);
                QString status = d.connected ? QStringLiteral("已连接")
                                             : (d.paired ? QStringLiteral("已配对")
                                                         : QStringLiteral("附近设备"));
                if (d.hasRssi && !d.connected)
                    status += QStringLiteral(" · 信号 %1 dBm").arg(d.rssi);
                drawText(p, status, QRectF(card.x() + 56, y + 33, card.width() - 140, 18),
                         10.5, QColor(100, 100, 100));

                const QRectF btn(card.x() + card.width() - 70, y + 19, 54, 26);
                bool btnHover = false;
                if (m_hover >= 0 && m_hover < (int)m_hits.size()) {
                    const Hit& h = m_hits[m_hover];
                    btnHover = h.id == HIT_PAIR && h.index == m_scroll + i;
                }
                p.setPen(Qt::NoPen);
                p.setBrush(btnHover ? QColor(0, 103, 192) : QColor(232, 241, 251));
                p.drawRoundedRect(btn, 13, 13);
                drawText(p, d.connected ? QStringLiteral("断开") : QStringLiteral("连接"),
                         btn, 10.5, btnHover ? Qt::white : QColor(0, 103, 192),
                         QFont::Normal, Qt::AlignCenter);

                if (i < rows - 1) {
                    p.setPen(QPen(QColor(240, 240, 240), 1));
                    p.drawLine(QPointF(card.x() + 56, y + 63.5),
                               QPointF(card.x() + card.width() - 14, y + 63.5));
                }
            }
            return;
        }

        if (m_scanning) {
            const QRectF spin(card.center().x() - 18, card.y() + 26, 36, 36);
            p.setPen(QPen(QColor(225, 225, 225), 3));
            p.setBrush(Qt::NoBrush);
            p.drawEllipse(spin);
            p.setPen(QPen(QColor(0, 103, 192), 3, Qt::SolidLine, Qt::RoundCap));
            p.drawArc(spin, (int)(m_spinner * 16), 110 * 16);
            drawText(p, QStringLiteral("正在扫描附近设备…"),
                     QRectF(card.x() + 20, card.y() + 72, card.width() - 40, 24), 14,
                     QColor(24, 24, 24), QFont::DemiBold, Qt::AlignCenter);
            drawText(p, QStringLiteral("BlueZ 扫描通常需要 8–15 秒"),
                     QRectF(card.x() + 20, card.y() + 98, card.width() - 40, 20), 10.5,
                     QColor(100, 100, 100), QFont::Normal, Qt::AlignCenter);
            return;
        }

        p.setPen(Qt::NoPen);
        p.setBrush(QColor(232, 241, 251));
        p.drawEllipse(QRectF(card.center().x() - 25, card.y() + 22, 50, 50));
        drawRune(p, QRectF(card.center().x() - 15, card.y() + 32, 30, 30),
                 QColor(0, 103, 192), 2.0);
        drawText(p, m_on ? QStringLiteral("未发现命名设备")
                         : QStringLiteral("蓝牙已关闭"),
                 QRectF(card.x() + 20, card.y() + 80, card.width() - 40, 22), 14,
                 QColor(24, 24, 24), QFont::DemiBold, Qt::AlignCenter);
        QString sub = !m_on ? QStringLiteral("打开开关后即可查看附近设备")
                            : (m_serialHidden > 0
                                   ? QStringLiteral("已过滤 %1 个蓝牙串口，可在托盘菜单中显示")
                                         .arg(m_serialHidden)
                                   : (m_hidden > 0
                                          ? QStringLiteral("已过滤 %1 个未命名设备，试试重新扫描")
                                                .arg(m_hidden)
                                          : QStringLiteral("点击右上角“刷新”开始扫描")));
        drawText(p, sub, QRectF(card.x() + 20, card.y() + 106, card.width() - 40, 30), 10.5,
                 QColor(100, 100, 100), QFont::Normal, Qt::AlignCenter);
    }

    void drawActions(QPainter& p) {
        drawText(p, QStringLiteral("快速操作"), rr(SHADOW + 20, SHADOW + 484, 160, 22), 13,
                 QColor(24, 24, 24), QFont::DemiBold);
        const QString labels[3] = {QStringLiteral("添加设备"), QStringLiteral("发送文件"),
                                   QStringLiteral("蓝牙设置")};
        for (int i = 0; i < 3; ++i) {
            const QRectF r(SHADOW + 16 + i * 120, SHADOW + 508, 110, 64);
            bool hover = false;
            if (m_hover >= 0 && m_hover < (int)m_hits.size()) {
                const Hit& h = m_hits[m_hover];
                hover = (h.id == HIT_ADD && i == 0) || (h.id == HIT_SEND && i == 1) ||
                        (h.id == HIT_SETTINGS && i == 2);
            }
            p.setPen(QPen(QColor(229, 229, 229), 1));
            p.setBrush(hover ? QColor(247, 247, 247) : Qt::white);
            p.drawRoundedRect(r, 12, 12);
            if (i == 0)
                drawPlus(p, QRectF(r.center().x() - 11, r.y() + 10, 22, 22),
                         QColor(0, 103, 192));
            else if (i == 1)
                drawSend(p, QRectF(r.center().x() - 11, r.y() + 10, 22, 22),
                         QColor(0, 103, 192));
            else
                drawGear(p, QRectF(r.center().x() - 11, r.y() + 9, 22, 22),
                         QColor(0, 103, 192));
            drawText(p, labels[i], QRectF(r.x(), r.y() + 36, r.width(), 20), 11,
                     QColor(24, 24, 24), QFont::Normal, Qt::AlignCenter);
        }
    }

    void drawFooter(QPainter& p) {
        p.setPen(QPen(QColor(232, 232, 232), 1));
        p.drawLine(QPointF(SHADOW + 20, SHADOW + 610),
                   QPointF(SHADOW + PANEL_W - 20, SHADOW + 610));
        drawText(p, QStringLiteral("Bluetooth Panel Sweetger  v") + QString::fromLatin1(kVersion),
                 rr(SHADOW + 20, SHADOW + 623, 220, 20), 9.5, QColor(100, 100, 100));
        drawText(p, QStringLiteral("修复"), rr(SHADOW + 252, SHADOW + 623, 40, 20), 9.5,
                 QColor(0, 103, 192), QFont::Normal, Qt::AlignCenter);

        const QRectF box(SHADOW + 296, SHADOW + 626, 13, 13);
        if (autostartEnabled()) {
            p.setPen(Qt::NoPen);
            p.setBrush(QColor(0, 103, 192));
            p.drawRoundedRect(box, 6.5, 6.5);
            p.setPen(QPen(Qt::white, 1.6, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
            p.drawLine(QPointF(box.x() + 3, box.center().y()),
                       QPointF(box.x() + 5.5, box.bottom() - 3));
            p.drawLine(QPointF(box.x() + 5.5, box.bottom() - 3),
                       QPointF(box.right() - 3, box.top() + 3));
        } else {
            p.setPen(QPen(QColor(170, 170, 170), 1.2));
            p.setBrush(Qt::NoBrush);
            p.drawRoundedRect(box, 6.5, 6.5);
        }
        drawText(p, QStringLiteral("开机自启"), rr(SHADOW + 314, SHADOW + 623, 60, 20), 9.5,
                 autostartEnabled() ? QColor(24, 24, 24) : QColor(100, 100, 100));
    }

    void drawToast(QPainter& p) {
        const qint64 now = QDateTime::currentMSecsSinceEpoch();
        if (m_toast.isEmpty() || now >= m_toastUntil) return;
        QFont f(fontFamily());
        f.setPixelSize(10);
        p.setFont(f);
        QFontMetrics fm(f);
        const int tw = std::min(340, fm.horizontalAdvance(m_toast) + 34);
        const QRectF r(SHADOW + (PANEL_W - tw) / 2.0, SHADOW + 566, tw, 34);
        p.setPen(Qt::NoPen);
        p.setBrush(QColor(28, 28, 30, 235));
        p.drawRoundedRect(r, 17, 17);
        p.setPen(QColor(255, 255, 255));
        p.drawText(r, Qt::AlignCenter, m_toast);
    }

    void showToast(const QString& text) {
        m_toast = text;
        m_toastUntil = QDateTime::currentMSecsSinceEpoch() + 3200;
        m_anim.start();
        update();
    }

    void runRepair() {
        if (m_bt) {
            m_bt->startAdmin(QStringLiteral("restart"));
            return;
        }
        const QString helper = QString::fromLatin1(kAdminHelper);
        if (!QFile::exists(helper)) {
            showToast(QStringLiteral("未找到修复脚本"));
            return;
        }
        if (!QProcess::startDetached(QStringLiteral("pkexec"),
                                     {helper, QStringLiteral("restart")}))
            showToast(QStringLiteral("修复需要 pkexec / 管理员授权"));
        else
            showToast(QStringLiteral("已请求管理员授权修复蓝牙"));
    }

    Bt* m_bt = nullptr;
    bool m_on = false;
    bool m_known = false;
    bool m_busy = false;
    bool m_scanning = false;
    bool m_scanned = false;
    bool m_menuOpen = false;
    int m_hidden = 0;
    int m_serialHidden = 0;
    int m_hover = -1;
    int m_scroll = 0;
    qreal m_toggleT = 0.0;
    qreal m_spinner = 0.0;
    qint64 m_toastUntil = 0;
    qint64 m_suppressUntil = 0;
    QString m_toast;
    QString m_alias;
    QVector<Device> m_devices;
    QVector<Hit> m_hits;
    QTimer m_anim;
    QElapsedTimer m_scanElapsed;
};

// ---------------------------------------------------------------------------
// Tray helpers
// ---------------------------------------------------------------------------

static QIcon makeTrayIcon(bool on, bool known) {
    QPixmap pm(64, 64);
    pm.fill(Qt::transparent);
    QPainter p(&pm);
    p.setRenderHint(QPainter::Antialiasing, true);
    const QColor color = !known ? QColor(150, 150, 150)
                                : (on ? QColor(0, 120, 215) : QColor(130, 130, 130));
    p.setPen(QPen(color, 5.0, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
    p.setBrush(Qt::NoBrush);
    const QRectF r(14, 10, 36, 44);
    const qreal cx = r.center().x();
    const qreal top = r.top();
    const qreal bot = r.bottom();
    const qreal left = r.left();
    const qreal right = r.right();
    QPainterPath path;
    path.moveTo(cx, top);
    path.lineTo(right, top + (bot - top) * 0.30);
    path.lineTo(left, top + (bot - top) * 0.70);
    path.lineTo(cx, bot);
    path.lineTo(right, top + (bot - top) * 0.70);
    path.lineTo(left, top + (bot - top) * 0.30);
    path.lineTo(cx, top);
    p.drawPath(path);
    if (!on) {
        p.setPen(Qt::NoPen);
        p.setBrush(QColor(190, 60, 60));
        p.drawEllipse(QPointF(50, 14), 4, 4);
    }
    p.end();
    return QIcon(pm);
}

// ---------------------------------------------------------------------------
// CLI helpers
// ---------------------------------------------------------------------------

static int runCli(bool dump, const QString& powerMode, int scanSeconds,
                   bool showAllSerial) {
    Bt bt;
    if (showAllSerial) bt.setHideSerialDevices(false);
    QTextStream out(stdout);
    QTextStream err(stderr);
    int exitCode = 0;

    QObject::connect(&bt, &Bt::failed, [&err](const QString& text) {
        err << "ERROR\t" << text << '\n';
        err.flush();
    });

    const auto printState = [&bt, &out]() {
        out << "ADAPTER\t" << (bt.present() ? 1 : 0) << '\t' << (bt.powered() ? 1 : 0)
            << '\t' << bt.adapterAlias() << '\t' << bt.adapterAddress() << '\n';
        const QVector<Device> devices = bt.devices();
        for (const Device& d : devices) {
            out << "DEVICE\t" << d.mac << '\t' << d.name << '\t'
                << (d.connected ? 1 : 0) << '\t' << (d.paired ? 1 : 0) << '\t'
                << (d.named ? 1 : 0) << '\t' << (d.hasRssi ? d.rssi : 0) << '\t'
                << (d.serial ? 1 : 0) << '\n';
        }
        out << "HIDDEN\t" << bt.hidden() << '\n';
        out << "SERIAL_HIDDEN\t" << bt.serialHidden() << '\n';
        out.flush();
    };

    if (!powerMode.isEmpty()) {
        const bool on = powerMode.compare(QStringLiteral("on"), Qt::CaseInsensitive) == 0;
        QTimer::singleShot(300, [&bt, on]() { bt.setPowered(on); });
        QTimer::singleShot(3200, [&bt, &out, &exitCode, on, printState]() {
            printState();
            exitCode = (bt.powered() == on) ? 0 : 1;
            QCoreApplication::quit();
        });
    } else if (scanSeconds >= 0) {
        QTimer::singleShot(200, [&bt]() {
            if (!bt.powered()) bt.setPowered(true);
        });
        QTimer::singleShot(1400, [&bt]() { bt.startScan(); });
        QTimer::singleShot(1400 + scanSeconds * 1000, [&bt]() { bt.stopScan(); });
        QTimer::singleShot(1400 + scanSeconds * 1000 + 1800,
                           [&out, &exitCode, printState]() {
                               printState();
                               QCoreApplication::quit();
                           });
    } else {
        QTimer::singleShot(dump ? 900 : 500, [&out, &exitCode, printState, dump]() {
            if (dump) printState();
            QCoreApplication::quit();
        });
    }
    QCoreApplication::exec();
    return exitCode;
}

// ---------------------------------------------------------------------------
// Entry point
// ---------------------------------------------------------------------------

int main(int argc, char** argv) {
    bool startup = false;
    bool noAutostart = false;
    bool dump = false;
    bool allSerial = false;
    QString screenshot;
    QString powerMode;
    int scanSeconds = -1;

    for (int i = 1; i < argc; ++i) {
        const QString a = QString::fromLocal8Bit(argv[i]);
        if (a == QStringLiteral("--startup")) startup = true;
        else if (a == QStringLiteral("--no-autostart")) noAutostart = true;
        else if (a == QStringLiteral("--dump")) dump = true;
        else if (a == QStringLiteral("--all")) allSerial = true;
        else if (a == QStringLiteral("--scan")) {
            scanSeconds = 10;
            if (i + 1 < argc) {
                bool ok = false;
                const int value = QString::fromLocal8Bit(argv[i + 1]).toInt(&ok);
                if (ok && value >= 0 && value <= 60) { scanSeconds = value; ++i; }
            }
        } else if (a == QStringLiteral("--power") && i + 1 < argc) {
            powerMode = QString::fromLocal8Bit(argv[++i]);
        } else if (a == QStringLiteral("--screenshot") && i + 1 < argc) {
            screenshot = QString::fromLocal8Bit(argv[++i]);
        }
    }

    if (dump || !powerMode.isEmpty() || scanSeconds >= 0) {
        QCoreApplication app(argc, argv);
        QCoreApplication::setApplicationName(QStringLiteral("Bluetooth Panel Sweetger"));
        QCoreApplication::setOrganizationName(QStringLiteral("Local"));
        return runCli(dump, powerMode, scanSeconds, allSerial);
    }

    QApplication app(argc, argv);
    QApplication::setApplicationName(QStringLiteral("Bluetooth Panel Sweetger"));
    QApplication::setOrganizationName(QStringLiteral("Local"));
    QApplication::setQuitOnLastWindowClosed(false);

    if (!screenshot.isEmpty()) {
        Panel panel(nullptr);
        QVector<Device> demoDevices;
        demoDevices.push_back({QStringLiteral("HUAWEI Mouse CD26-R"),
                               QStringLiteral("C5:DB:81:41:76:41"), QString(), QString(), false, false, false, false, true, false, false, 0});
        demoDevices.push_back({QStringLiteral("HUAWEI WATCH FIT 3-94E"),
                               QStringLiteral("C0:D0:12:24:59:4E"), QString(), QStringLiteral("watch"), false, true, false, false, true, false, false, 0});
        demoDevices.push_back({QStringLiteral("TWS"),
                               QStringLiteral("41:42:35:86:24:C3"), QString(), QStringLiteral("audio-headset"), true, true, true, false, true, false, true, -52});
        panel.setDemo(true, demoDevices, 28, 10);
        panel.renderPreview(screenshot);
        return 0;
    }

    // Single instance: a second launch just opens the existing panel.
    const QString serverName = QString::fromLatin1(kServiceName) + QLatin1Char('-') +
                               QString::number(getuid());
    {
        QLocalSocket probe;
        probe.connectToServer(serverName);
        if (probe.waitForConnected(250)) {
            probe.write("show\n");
            probe.waitForBytesWritten(250);
            return 0;
        }
    }
    QLocalServer server;
    QLocalServer::removeServer(serverName);
    server.listen(serverName);

    Bt bt;

    QSettings settings;
    if (!noAutostart && !settings.value(QStringLiteral("autostartConfigured"), false).toBool()) {
        writeAutostart(true);
        settings.setValue(QStringLiteral("autostartConfigured"), true);
    }

    Panel panel(&bt);
    QObject::connect(&server, &QLocalServer::newConnection, &panel, [&server, &panel]() {
        while (QLocalSocket* socket = server.nextPendingConnection()) {
            QObject::connect(socket, &QLocalSocket::disconnected, socket,
                             &QLocalSocket::deleteLater);
            socket->readAll();
            panel.showPanel();
            socket->disconnectFromServer();
        }
    });

    QSystemTrayIcon tray(makeTrayIcon(bt.powered(), bt.present()));
    tray.setToolTip(QStringLiteral("蓝牙快控 Sweetger"));

    QMenu menu;
    QAction* openAct = menu.addAction(QStringLiteral("打开蓝牙面板"));
    QAction* powerAct = menu.addAction(QStringLiteral("蓝牙开关"));
    QAction* scanAct = menu.addAction(QStringLiteral("扫描附近设备"));
    QMenu* deviceMenu = menu.addMenu(QStringLiteral("设备"));
    menu.addSeparator();
    QAction* discoverableAct = menu.addAction(QStringLiteral("允许被发现"));
    discoverableAct->setCheckable(true);
    QAction* serialAct = menu.addAction(QStringLiteral("隐藏蓝牙串口设备（UART/SPP）"));
    serialAct->setCheckable(true);
    QAction* bluemanAct = menu.addAction(QStringLiteral("隐藏 Blueman 蓝牙图标（单图标）"));
    bluemanAct->setCheckable(true);
    QAction* settingsAct = menu.addAction(QStringLiteral("系统蓝牙设置"));
    menu.addSeparator();
    QAction* autoAct = menu.addAction(QStringLiteral("开机自启动"));
    autoAct->setCheckable(true);
    autoAct->setChecked(autostartEnabled());
    menu.addSeparator();
    QAction* quitAct = menu.addAction(QStringLiteral("退出"));

    const auto escapeAmp = [](QString s) { s.replace(QLatin1Char('&'), QStringLiteral("&&")); return s; };

    const auto rebuildDeviceMenu = [&bt, deviceMenu, escapeAmp]() {
        deviceMenu->clear();
        const QVector<Device> devices = bt.devices();
        if (devices.isEmpty()) {
            QAction* empty = deviceMenu->addAction(QStringLiteral("没有可用设备"));
            empty->setEnabled(false);
            return;
        }
        int count = 0;
        for (const Device& d : devices) {
            if (count++ >= 10) break;
            const QString label = (d.connected ? QStringLiteral("断开  ")
                                               : QStringLiteral("连接  ")) +
                                  escapeAmp(d.name);
            QAction* action = deviceMenu->addAction(label);
            const QString mac = d.mac;
            QObject::connect(action, &QAction::triggered, &bt,
                             [&bt, mac]() { bt.toggleConnection(mac); });
        }
    };

    const auto refreshTray = [&bt, &tray, powerAct, discoverableAct, serialAct,
                              rebuildDeviceMenu]() {
        powerAct->setText(bt.powered() ? QStringLiteral("关闭蓝牙")
                                       : QStringLiteral("打开蓝牙"));
        powerAct->setEnabled(bt.present());
        discoverableAct->setEnabled(bt.present());
        discoverableAct->setChecked(bt.discoverable());
        serialAct->setChecked(bt.hideSerialDevices());
        tray.setIcon(makeTrayIcon(bt.powered(), bt.present()));
        tray.setToolTip(QStringLiteral("蓝牙快控 Sweetger\n%1")
                            .arg(bt.present()
                                     ? (bt.powered() ? QStringLiteral("已开启 · %1").arg(bt.adapterAlias())
                                                     : QStringLiteral("已关闭"))
                                     : QStringLiteral("蓝牙不可用")));
        rebuildDeviceMenu();
    };

    QObject::connect(openAct, &QAction::triggered, &panel, &Panel::togglePanel);
    QObject::connect(powerAct, &QAction::triggered, &bt, [&bt]() { bt.setPowered(!bt.powered()); });
    QObject::connect(scanAct, &QAction::triggered, &bt, &Bt::startScan);
    QObject::connect(discoverableAct, &QAction::triggered, &bt,
                     [&bt, discoverableAct]() { bt.setDiscoverable(discoverableAct->isChecked()); });
    QObject::connect(serialAct, &QAction::triggered, &panel,
                     [&bt, serialAct, &settings]() {
                         const bool hide = serialAct->isChecked();
                         bt.setHideSerialDevices(hide);
                         settings.setValue(QStringLiteral("hideSerialDevices"), hide);
                     });
    QObject::connect(settingsAct, &QAction::triggered, &panel, []() {
        if (!openSystemBluetoothSettings())
            QMessageBox::information(nullptr, QStringLiteral("蓝牙设置"),
                                     QStringLiteral("未找到系统蓝牙设置程序，请安装 blueman 或使用 bluetoothctl。"));
    });
    QObject::connect(quitAct, &QAction::triggered, &app, [&app]() { app.quit(); });
    QObject::connect(autoAct, &QAction::triggered, &panel, [autoAct]() {
        writeAutostart(!autostartEnabled());
        autoAct->setChecked(autostartEnabled());
    });
    QObject::connect(bluemanAct, &QAction::triggered, &panel, [&tray, bluemanAct, &settings]() {
        const bool hide = bluemanAct->isChecked();
        setBluemanHidden(hide);
        settings.setValue(QStringLiteral("hideBlueman"), hide);
        tray.showMessage(QStringLiteral("蓝牙快控 Sweetger"),
                         hide ? QStringLiteral("已隐藏 Blueman 托盘图标，只保留本插件图标")
                              : QStringLiteral("已恢复 Blueman 托盘图标"),
                         QSystemTrayIcon::Information, 3000);
    });

    QObject::connect(&bt, &Bt::stateChanged, &panel, refreshTray);
    QObject::connect(&bt, &Bt::devicesChanged, &panel, rebuildDeviceMenu);
    QObject::connect(&tray, &QSystemTrayIcon::activated, &panel,
                     [&panel](QSystemTrayIcon::ActivationReason reason) {
                         if (reason == QSystemTrayIcon::Trigger ||
                             reason == QSystemTrayIcon::DoubleClick)
                             panel.togglePanel();
                     });
    const bool hideSerial = settings.value(QStringLiteral("hideSerialDevices"), true).toBool();
    serialAct->setChecked(hideSerial);
    bt.setHideSerialDevices(hideSerial);

    tray.setContextMenu(&menu);
    tray.show();
    refreshTray();

    // Cinnamon ships Blueman alongside the built-in Bluetooth stack; that is
    // the second tray icon users see.  On first run, take over the tray and
    // leave the user a one-click way to restore Blueman.
    if (!settings.contains(QStringLiteral("hideBlueman")) &&
        qEnvironmentVariable("XDG_CURRENT_DESKTOP").contains(QStringLiteral("Cinnamon"),
                                                             Qt::CaseInsensitive) &&
        QFile::exists(QStringLiteral("/usr/bin/blueman-applet"))) {
        settings.setValue(QStringLiteral("hideBlueman"), true);
        bluemanAct->setChecked(true);
        setBluemanHidden(true);
        QTimer::singleShot(1200, &tray, [&tray]() {
            tray.showMessage(QStringLiteral("蓝牙快控 Sweetger"),
                             QStringLiteral("已接管托盘图标：Blueman 图标已隐藏，可在菜单中恢复。"),
                             QSystemTrayIcon::Information, 4000);
        });
    }
    bluemanAct->setChecked(
        settings.value(QStringLiteral("hideBlueman"), bluemanHidden()).toBool());
    if (bluemanAct->isChecked()) setBluemanHidden(true);

    bt.refresh();
    if (!startup) {
        panel.showPanel();
    } else if (!QSystemTrayIcon::isSystemTrayAvailable()) {
        panel.showPanel();
    }

    return app.exec();
}

#include "main.moc"
