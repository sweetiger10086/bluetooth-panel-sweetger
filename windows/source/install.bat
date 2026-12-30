@echo off
setlocal
taskkill /IM BluetoothPanel.exe /F >nul 2>&1
set "DEST=%LOCALAPPDATA%\Programs\BluetoothPanel"
if not exist "%DEST%" mkdir "%DEST%"
copy /Y "%~dp0BluetoothPanel.exe" "%DEST%\" >nul
copy /Y "%~dp0repair-bluetooth.ps1" "%DEST%\" >nul
copy /Y "%~dp0README.txt" "%DEST%\" >nul
reg delete "HKCU\Software\BluetoothPanel" /v AutostartConfigured /f >nul 2>&1
start "" "%DEST%\BluetoothPanel.exe"
echo.
echo Installed to: %DEST%
echo The panel will appear now and will auto-start at logon.
echo Right-click the tray icon for more options.
echo.
pause
