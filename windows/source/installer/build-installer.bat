@echo off
setlocal
set "ROOT=%~dp0.."
if not exist "%~dp0payload" mkdir "%~dp0payload"
copy /Y "%ROOT%\BluetoothPanel.exe" "%~dp0payload\BluetoothPanel.exe" >nul
copy /Y "%ROOT%\repair-bluetooth.ps1" "%~dp0payload\repair-bluetooth.ps1" >nul
copy /Y "%ROOT%\README.txt" "%~dp0payload\README.txt" >nul
copy /Y "%ROOT%\uninstall.bat" "%~dp0payload\uninstall.bat" >nul
windres installer.rc -o installer_res.o
if errorlevel 1 exit /b 1
g++ -std=c++17 -O2 -municode -mwindows installer.cpp installer_res.o -o "%~dp0..\..\BluetoothPanel-Setup-1.0.exe" ^
  -static -static-libgcc -static-libstdc++ ^
  -lole32 -luuid -lshell32 -lshlwapi -ladvapi32 -lcomctl32
if errorlevel 1 exit /b 1
echo Built BluetoothPanel-Setup-1.0.exe
pause
