Bluetooth Panel - Windows source
================================

Layout
------
main.cpp / bt.cpp / bt.h       Application source (Win32 + GDI+ + WinRT ABI)
app.rc / app.manifest / app.ico Resources
build-app.bat                  Builds BluetoothPanel.exe

installer\                     EXE installer source
  installer.cpp                Per-user installer (Win32)
  installer.rc                 Embeds the app + repair script + README + uninstaller
  installer.manifest           asInvoker, PerMonitorV2
  build-installer.bat          Builds BluetoothPanel-Setup-1.0.exe

install.bat / uninstall.bat    Portable install helpers
repair-bluetooth.ps1           Optional administrator repair script
README.txt                     End-user documentation

Build (Windows 10 x64)
----------------------
1. Install MinGW-w64 with C++17 and windres.
   Tested with w64devkit 2.12.0 / GCC 16.2.0.
2. Run build-app.bat. This produces BluetoothPanel.exe.
3. Run installer\build-installer.bat. It prepares installer\payload from the
   files above and produces BluetoothPanel-Setup-1.0.exe in the package root.

Notes
-----
- The app is a single statically linked EXE; only Windows system DLLs are used.
- Bluetooth radio control uses Windows.Devices.Radios through the WinRT ABI.
- Nearby devices are enumerated with DeviceInformation AQS queries; unnamed
  BLE endpoints are filtered out.
- The installer is per-user, never requests elevation, and writes only:
    %LOCALAPPDATA%\Programs\BluetoothPanel
    HKCU\Software\Microsoft\Windows\CurrentVersion\Run
    HKCU\Software\BluetoothPanel
    Start Menu shortcuts
