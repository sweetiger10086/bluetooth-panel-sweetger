@echo off
setlocal
where g++ >nul 2>&1
if errorlevel 1 (
  echo g++ was not found in PATH. Install w64devkit or MSYS2 MinGW-w64.
  pause
  exit /b 1
)
where windres >nul 2>&1
if errorlevel 1 (
  echo windres was not found in PATH.
  pause
  exit /b 1
)
windres app.rc -o app_res.o
if errorlevel 1 exit /b 1
g++ -std=c++17 -O2 -municode -mwindows main.cpp bt.cpp app_res.o -o BluetoothPanel.exe ^
  -static -static-libgcc -static-libstdc++ ^
  -lgdiplus -ldwmapi -lshell32 -luser32 -lole32 -lruntimeobject -luuid ^
  -lbthprops -lbluetoothapis -ladvapi32 -lshlwapi -lcomctl32
if errorlevel 1 exit /b 1
echo Built BluetoothPanel.exe
pause
