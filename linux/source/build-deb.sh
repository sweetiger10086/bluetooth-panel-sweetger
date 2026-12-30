#!/usr/bin/env bash
set -euo pipefail

HERE="$(cd "$(dirname "$0")" && pwd)"
BUILD="$HERE/build"
ROOT="$HERE/pkgroot"
DEB="$HERE/bluetooth-panel-sweetger_1.4_amd64.deb"

rm -rf "$BUILD" "$ROOT"
cmake -S "$HERE" -B "$BUILD" -DCMAKE_BUILD_TYPE=Release -DCMAKE_INSTALL_PREFIX=/usr
cmake --build "$BUILD" -j"$(nproc)"
DESTDIR="$ROOT" cmake --install "$BUILD"

mkdir -p "$ROOT/DEBIAN"
cat > "$ROOT/DEBIAN/control" <<'EOF'
Package: bluetooth-panel-sweetger
Version: 1.4
Section: utils
Priority: optional
Architecture: amd64
Depends: libc6, libstdc++6, libqt6core6t64 | libqt6core6, libqt6gui6, libqt6widgets6, libqt6dbus6, libqt6network6, qt6-qpa-plugins, qt6-wayland, libgl1, libegl1, bluez, rfkill, fonts-wqy-microhei | fonts-noto-cjk
Recommends: pkexec, bluez-tools, blueman, mate-polkit | polkit-kde-agent-1 | lxpolkit
Maintainer: Local <local@localhost>
Description: Bluetooth quick panel for Debian 13
 A native Qt 6 system-tray Bluetooth panel with a Windows 11 inspired UI.
 It talks to BlueZ over the system D-Bus, so power state, discovery, pairing
 and connections are shared with the desktop's own Bluetooth stack.  Unnamed
 BLE advertisers and redundant UART/serial devices are filtered, and the
 panel can take over the tray icon from Blueman.  A passwordless sudoers rule for the
 root-owned repair helper is created automatically at install time.
EOF

cat > "$ROOT/DEBIAN/postinst" <<'EOF'
#!/bin/sh
set -e

# Grant the repair module passwordless sudo at install time.  The rule is
# limited to the root-owned helper script; the GUI never runs as root.
helper="/usr/lib/bluetooth-panel-sweetger/bt-admin-helper.sh"
target="/etc/sudoers.d/bluetooth-panel-sweetger"
if command -v visudo >/dev/null 2>&1 && [ ! -e "$target" ] && [ -x "$helper" ]; then
    user="${SUDO_USER:-}"
    if [ -n "$user" ] && [ "$user" != "root" ] && id "$user" >/dev/null 2>&1; then
        rule="$user ALL=(root) NOPASSWD: $helper"
    elif getent group bluetooth >/dev/null 2>&1; then
        rule="%bluetooth ALL=(root) NOPASSWD: $helper"
    else
        rule="ALL ALL=(root) NOPASSWD: $helper"
    fi
    tmp="$(mktemp)"
    printf '# Bluetooth Panel Sweetger: passwordless repair helper only.\n%s\n' "$rule" > "$tmp"
    install -m 0440 -o root -g root "$tmp" "$target" || true
    rm -f "$tmp"
    visudo -cf "$target" >/dev/null 2>&1 || rm -f "$target"
fi

if command -v update-desktop-database >/dev/null 2>&1; then
    update-desktop-database -q || true
fi
if command -v gtk-update-icon-cache >/dev/null 2>&1; then
    gtk-update-icon-cache -q -t /usr/share/icons/hicolor || true
fi
exit 0
EOF

cat > "$ROOT/DEBIAN/postrm" <<'EOF'
#!/bin/sh
set -e
if [ "$1" = "remove" ] || [ "$1" = "purge" ]; then
    rm -f /etc/sudoers.d/bluetooth-panel-sweetger
fi
if command -v update-desktop-database >/dev/null 2>&1; then
    update-desktop-database -q || true
fi
if command -v gtk-update-icon-cache >/dev/null 2>&1; then
    gtk-update-icon-cache -q -t /usr/share/icons/hicolor || true
fi
exit 0
EOF

chmod 0755 "$ROOT/DEBIAN/postinst" "$ROOT/DEBIAN/postrm"

dpkg-deb --build --root-owner-group "$ROOT" "$DEB"
echo "Built: $DEB"
