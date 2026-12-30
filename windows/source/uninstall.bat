@echo off
setlocal
taskkill /IM BluetoothPanel.exe /F >nul 2>&1
reg delete "HKCU\Software\Microsoft\Windows\CurrentVersion\Run" /v BluetoothPanel /f >nul 2>&1
reg delete "HKCU\Software\BluetoothPanel" /f >nul 2>&1
set "DEST=%LOCALAPPDATA%\Programs\BluetoothPanel"
if exist "%DEST%" rmdir /s /q "%DEST%"
echo.
echo Bluetooth Panel has been removed.
echo.
pause
