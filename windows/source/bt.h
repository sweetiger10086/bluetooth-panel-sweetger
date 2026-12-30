#pragma once

#include <windows.h>
#include <string>
#include <vector>

enum class BtRadioState {
    Unknown = 0,
    On = 1,
    Off = 2,
    Disabled = 3,
};

struct BtDevice {
    std::wstring name;
    std::wstring id;
    std::wstring address;
    bool ble = true;
    bool connected = false;
    bool paired = false;
};

struct BtScanResult {
    std::vector<BtDevice> devices;
    int total = 0;
    int hidden = 0;
    bool radioOn = false;
    HRESULT hr = S_OK;
};

class BtService {
public:
    static bool initialize();
    static void shutdown();

    static BtRadioState radioState();
    static bool setRadioState(bool on);

    static BtScanResult scanNearby();
    static std::vector<BtDevice> pairedDevices();
};
