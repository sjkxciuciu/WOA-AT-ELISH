@echo off
setlocal
cd /d "%~dp0"
fltmc >nul 2>&1
if errorlevel 1 (
  echo Run this file as Administrator.
  pause
  exit /b 1
)
if not exist "pkg\qcwlan6800sc8180.inf" (
  echo The Wi-Fi driver package is missing.
  pause
  exit /b 2
)
echo Installing the signed Qualcomm QCA639x ARM64 driver...
pnputil /add-driver "pkg\qcwlan6800sc8180.inf" /install > "%~dp0install-wifi.log" 2>&1
set RC=%ERRORLEVEL%
type "%~dp0install-wifi.log"
echo.
echo Installer exit code: %RC%
echo Log: %~dp0install-wifi.log
pause
exit /b %RC%
