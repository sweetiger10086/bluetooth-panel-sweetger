#include "bt.h"

#include <windows.h>
#include <roapi.h>
#include <winstring.h>
#include <wrl/client.h>
#include <windows.foundation.h>
#include <windows.foundation.collections.h>
#include <windows.devices.radios.h>
#include <windows.devices.enumeration.h>
#include <windows.devices.bluetooth.h>
#include <bluetoothapis.h>

#include <algorithm>
#include <cstdio>
#include <cwctype>
#include <string>
#include <vector>

using Microsoft::WRL::ComPtr;
using namespace ABI::Windows::Foundation;
using namespace ABI::Windows::Foundation::Collections;
using namespace ABI::Windows::Devices::Radios;
using namespace ABI::Windows::Devices::Enumeration;

namespace {

constexpr wchar_t kRadioClass[] = L"Windows.Devices.Radios.Radio";
constexpr wchar_t kDeviceInfoClass[] = L"Windows.Devices.Enumeration.DeviceInformation";

void ensureWinRT() {
    HRESULT hr = RoInitialize(RO_INIT_MULTITHREADED);
    (void)hr;
}

class HString {
public:
    HString() = default;
    explicit HString(const wchar_t* s) {
        if (s) WindowsCreateString(s, (UINT32)wcslen(s), &h_);
    }
    ~HString() {
        if (h_) WindowsDeleteString(h_);
    }
    HString(const HString&) = delete;
    HString& operator=(const HString&) = delete;
    HSTRING get() const { return h_; }
    HSTRING* put() { return &h_; }
    std::wstring str() const {
        if (!h_) return L"";
        UINT32 len = 0;
        const wchar_t* p = WindowsGetStringRawBuffer(h_, &len);
        return p ? std::wstring(p, p + len) : L"";
    }
private:
    HSTRING h_ = nullptr;
};

template <typename T>
bool waitFor(IAsyncOperation<T>* op, DWORD timeoutMs = 6000) {
    if (!op) return false;
    ComPtr<IAsyncInfo> info;
    if (FAILED(op->QueryInterface(IID_PPV_ARGS(&info)))) return false;
    AsyncStatus status = Started;
    const DWORD step = 15;
    for (DWORD waited = 0; waited < timeoutMs; waited += step) {
        info->get_Status(&status);
        if (status != Started) break;
        Sleep(step);
    }
    return status == Completed;
}

bool getBluetoothRadio(ComPtr<IRadio>& out, BtRadioState* state) {
    ensureWinRT();
    HString cls(kRadioClass);
    ComPtr<IRadioStatics> statics;
    if (FAILED(RoGetActivationFactory(cls.get(), IID_PPV_ARGS(&statics)))) return false;

    ComPtr<IAsyncOperation<IVectorView<Radio*>*>> op;
    if (FAILED(statics->GetRadiosAsync(&op))) return false;
    if (!waitFor(op.Get())) return false;

    ComPtr<IVectorView<Radio*>> radios;
    if (FAILED(op->GetResults(&radios))) return false;

    UINT32 count = 0;
    radios->get_Size(&count);
    for (UINT32 i = 0; i < count; ++i) {
        ComPtr<IRadio> radio;
        if (FAILED(radios->GetAt(i, &radio))) continue;
        RadioKind kind = RadioKind_Other;
        radio->get_Kind(&kind);
        if (kind != RadioKind_Bluetooth) continue;
        out = radio;
        if (state) {
            RadioState s = RadioState_Unknown;
            radio->get_State(&s);
            switch (s) {
            case RadioState_On: *state = BtRadioState::On; break;
            case RadioState_Off: *state = BtRadioState::Off; break;
            case RadioState_Disabled: *state = BtRadioState::Disabled; break;
            default: *state = BtRadioState::Unknown; break;
            }
        }
        return true;
    }
    return false;
}

std::wstring formatAddress(const BLUETOOTH_ADDRESS& a) {
    wchar_t buf[32] = {};
    swprintf(buf, 32, L"%02X:%02X:%02X:%02X:%02X:%02X",
        a.rgBytes[5], a.rgBytes[4], a.rgBytes[3],
        a.rgBytes[2], a.rgBytes[1], a.rgBytes[0]);
    return buf;
}

std::wstring normalizeAddress(const std::wstring& id) {
    if (id.empty()) return L"";
    size_t pos = id.rfind(L'-');
    std::wstring addr = (pos == std::wstring::npos) ? id : id.substr(pos + 1);
    for (auto& c : addr) c = (wchar_t)towupper(c);
    return addr;
}

bool isKnownDeviceName(const std::wstring& name) {
    if (name.empty()) return false;
    // Windows 10 sometimes returns literal placeholders for unresolved names.
    if (_wcsicmp(name.c_str(), L"未知设备") == 0) return false;
    if (_wcsicmp(name.c_str(), L"Unknown Device") == 0) return false;
    if (_wcsicmp(name.c_str(), L"Unknown") == 0) return false;
    return true;
}

void appendUnique(std::vector<BtDevice>& out, const BtDevice& d) {
    for (const auto& e : out) {
        if (_wcsicmp(e.name.c_str(), d.name.c_str()) == 0) return;
        if (!d.address.empty() && !e.address.empty()) {
            if (_wcsicmp(e.address.c_str(), d.address.c_str()) == 0) return;
        }
    }
    out.push_back(d);
}

std::vector<BtDevice> collectBle(bool paired, int* totalOut) {
    std::vector<BtDevice> result;
    int total = 0;
    ensureWinRT();

    HString cls(kDeviceInfoClass);
    ComPtr<IDeviceInformationStatics> statics;
    if (FAILED(RoGetActivationFactory(cls.get(), IID_PPV_ARGS(&statics)))) {
        if (totalOut) *totalOut = 0;
        return result;
    }

    HString selector(
        L"System.Devices.DevObjectType:=5 AND System.Devices.Aep.ProtocolId:=\"{BB7BB05E-5972-42B5-94FC-76EAA7084D49}\" AND System.Devices.Aep.IsPaired:=System.StructuredQueryType.Boolean#False");
    ComPtr<IAsyncOperation<DeviceInformationCollection*>> op;
    HRESULT fhr = statics->FindAllAsyncAqsFilter(selector.get(), &op);
    if (FAILED(fhr)) {
        if (totalOut) *totalOut = 0;
        return result;
    }
    if (!waitFor(op.Get(), 45000)) {
        if (totalOut) *totalOut = 0;
        return result;
    }

    ComPtr<IVectorView<DeviceInformation*>> coll;
    HRESULT ghr = op->GetResults(&coll);
    if (FAILED(ghr)) {
        if (totalOut) *totalOut = 0;
        return result;
    }

    UINT32 count = 0;
    coll->get_Size(&count);
    total = (int)count;
    for (UINT32 i = 0; i < count; ++i) {
        ComPtr<IDeviceInformation> dev;
        if (FAILED(coll->GetAt(i, &dev))) continue;
        HString hname, hid;
        dev->get_Name(hname.put());
        dev->get_Id(hid.put());
        std::wstring name = hname.str();
        std::wstring id = hid.str();
        BtDevice d;
        d.name = name;
        d.id = id;
        d.address = normalizeAddress(id);
        d.ble = true;
        d.paired = paired;
        if (!isKnownDeviceName(name)) continue;
        appendUnique(result, d);
    }
    if (totalOut) *totalOut = total;
    return result;
}

std::vector<BtDevice> collectClassic(bool paired, bool inquiry, int* totalOut) {
    std::vector<BtDevice> result;
    int total = 0;
    BLUETOOTH_FIND_RADIO_PARAMS rp = { sizeof(rp) };
    HANDLE radio = nullptr;
    HBLUETOOTH_RADIO_FIND rf = BluetoothFindFirstRadio(&rp, &radio);
    if (!rf) {
        if (totalOut) *totalOut = 0;
        return result;
    }
    do {
        BLUETOOTH_DEVICE_SEARCH_PARAMS sp = { sizeof(sp) };
        sp.fReturnAuthenticated = paired ? TRUE : FALSE;
        sp.fReturnRemembered = paired ? TRUE : FALSE;
        sp.fReturnUnknown = paired ? FALSE : TRUE;
        sp.fReturnConnected = TRUE;
        sp.fIssueInquiry = inquiry ? TRUE : FALSE;
        sp.cTimeoutMultiplier = inquiry ? 8 : 2;
        sp.hRadio = radio;

        BLUETOOTH_DEVICE_INFO di = { sizeof(di) };
        HBLUETOOTH_DEVICE_FIND df = BluetoothFindFirstDevice(&sp, &di);
        if (df) {
            do {
                ++total;
                std::wstring name = di.szName;
                if (!isKnownDeviceName(name)) {
                    di.dwSize = sizeof(di);
                    continue;
                }
                BtDevice d;
                d.name = name;
                d.address = formatAddress(di.Address);
                d.ble = false;
                d.paired = paired || di.fAuthenticated || di.fRemembered;
                d.connected = di.fConnected != FALSE;
                appendUnique(result, d);
                di.dwSize = sizeof(di);
            } while (BluetoothFindNextDevice(df, &di));
            BluetoothFindDeviceClose(df);
        }
        CloseHandle(radio);
    } while (BluetoothFindNextRadio(rf, &radio));
    BluetoothFindRadioClose(rf);
    if (totalOut) *totalOut = total;
    return result;
}

} // namespace

bool BtService::initialize() {
    ensureWinRT();
    return true;
}

void BtService::shutdown() {
    // WinRT is process-scoped; nothing required here.
}

BtRadioState BtService::radioState() {
    ComPtr<IRadio> radio;
    BtRadioState state = BtRadioState::Unknown;
    if (!getBluetoothRadio(radio, &state)) return BtRadioState::Unknown;
    return state;
}

bool BtService::setRadioState(bool on) {
    ComPtr<IRadio> radio;
    BtRadioState current = BtRadioState::Unknown;
    if (!getBluetoothRadio(radio, &current)) return false;
    if ((on && current == BtRadioState::On) || (!on && current == BtRadioState::Off)) return true;

    ensureWinRT();
    ComPtr<IAsyncOperation<RadioAccessStatus>> op;
    HRESULT hr = radio->SetStateAsync(on ? RadioState_On : RadioState_Off, &op);
    if (FAILED(hr) || !waitFor(op.Get(), 8000)) return false;

    RadioAccessStatus status = (RadioAccessStatus)0;
    if (FAILED(op->GetResults(&status))) return false;
    if (status != RadioAccessStatus_Allowed && status != RadioAccessStatus_Unspecified) return false;

    // Give the radio a moment to settle and verify the requested state.
    Sleep(250);
    BtRadioState now = radioState();
    return on ? (now == BtRadioState::On) : (now == BtRadioState::Off);
}

BtScanResult BtService::scanNearby() {
    BtScanResult r;
    r.radioOn = true;
    // Skip a WinRT radio query here: the AEP enumeration below can be delayed
    // by the radio manager on some Intel Bluetooth stacks.

    int bleTotal = 0;
    auto ble = collectBle(false, &bleTotal);
    int classicTotal = 0;
    auto classic = collectClassic(false, false, &classicTotal);

    r.total = bleTotal + classicTotal;
    r.devices = std::move(ble);
    for (const auto& d : classic) appendUnique(r.devices, d);

    // Keep the panel calm: sort named devices, but put connected/paired first.
    std::stable_sort(r.devices.begin(), r.devices.end(), [](const BtDevice& a, const BtDevice& b) {
        if (a.connected != b.connected) return a.connected > b.connected;
        return _wcsicmp(a.name.c_str(), b.name.c_str()) < 0;
    });

    r.hidden = r.total - (int)r.devices.size();
    if (r.hidden < 0) r.hidden = 0;
    r.hr = S_OK;
    return r;
}

std::vector<BtDevice> BtService::pairedDevices() {
    // Querying the paired BLE AQS filter can hang on some Windows 10 Bluetooth
    // stacks, so pair state is taken from the classic device cache instead.
    int classicTotal = 0;
    auto classic = collectClassic(true, false, &classicTotal);
    std::stable_sort(classic.begin(), classic.end(), [](const BtDevice& a, const BtDevice& b) {
        if (a.connected != b.connected) return a.connected > b.connected;
        return _wcsicmp(a.name.c_str(), b.name.c_str()) < 0;
    });
    return classic;
}
