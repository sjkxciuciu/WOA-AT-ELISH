@echo off
setlocal
rem One-shot signed driver installation on the next Windows boot.
rem No operation is performed until the known disk layout is verified.
cd /d X:\elish
set ESP_OFF=145549688832
set WIN_OFF=146086559744
rawdisk find 61880320 > X:\elish\wifi-service-find.txt
find "PhysicalDrive0: 4096-byte sectors, 61880320 LBAs  <== match" X:\elish\wifi-service-find.txt >nul || goto :bad_disk
diskpart /s X:\elish\dp-check.txt > X:\elish\wifi-service-check.log
find "%ESP_OFF%" X:\elish\wifi-service-check.log >nul || goto :bad_disk
find "%WIN_OFF%" X:\elish\wifi-service-check.log >nul || goto :bad_disk
diskpart /s X:\elish\dp-letters.txt > X:\elish\wifi-service-letters.log
if not exist W:\Windows\System32\ntoskrnl.exe goto :bad_win
if not exist W:\ElishDrivers\WiFi\pkg\qcwlan6800sc8180.inf goto :bad_pkg
if not exist X:\elish\wifi\install-service.exe goto :bad_service

copy /y X:\elish\wifi\install-service.exe W:\Windows\System32\ElishWifiInstall.exe >nul || goto :bad_copy
reg load HKLM\ELISH_SYS W:\Windows\System32\config\SYSTEM >nul || goto :bad_reg
set RAW=0
for /f "tokens=3" %%v in ('reg query HKLM\ELISH_SYS\Select /v Default ^| find /i "Default"') do set RAW=%%v
set /a CTRL=%RAW% >nul
if %CTRL% LSS 1 goto :bad_select
if %CTRL% GTR 9 goto :bad_select
set SERVICE_KEY=HKLM\ELISH_SYS\ControlSet00%CTRL%\Services\ElishWifiInstall
reg delete "%SERVICE_KEY%" /f >nul 2>&1
set STEP=Type
reg add "%SERVICE_KEY%" /v Type /t REG_DWORD /d 16 /f || goto :bad_reg_loaded
set STEP=Start
reg add "%SERVICE_KEY%" /v Start /t REG_DWORD /d 2 /f || goto :bad_reg_loaded
set STEP=ErrorControl
reg add "%SERVICE_KEY%" /v ErrorControl /t REG_DWORD /d 1 /f || goto :bad_reg_loaded
set STEP=ImagePath
reg add "%SERVICE_KEY%" /v ImagePath /t REG_EXPAND_SZ /d "%%SystemRoot%%\System32\ElishWifiInstall.exe" /f || goto :bad_reg_loaded
set STEP=ObjectName
reg add "%SERVICE_KEY%" /v ObjectName /t REG_SZ /d LocalSystem /f || goto :bad_reg_loaded
reg query "%SERVICE_KEY%" /s
reg unload HKLM\ELISH_SYS >nul || goto :bad_unload
echo One-time Wi-Fi installer staged; boot Windows and check
echo C:\ElishDrivers\WiFi\install-service.log and pnputil-output.txt.
goto :end

:bad_disk
echo STOP: disk layout mismatch; nothing changed.
goto :end
:bad_win
echo STOP: Windows partition not mounted at W:.
goto :end
:bad_pkg
echo STOP: Wi-Fi package not present on Windows partition.
goto :end
:bad_service
echo STOP: installer service executable missing.
goto :end
:bad_copy
echo STOP: unable to copy installer executable.
goto :end
:bad_reg
echo STOP: unable to load offline SYSTEM hive.
goto :end
:bad_select
echo STOP: unexpected ControlSet selection.
reg unload HKLM\ELISH_SYS >nul
goto :end
:bad_reg_loaded
echo STOP: offline service registry write failed at %STEP%.
reg delete "%SERVICE_KEY%" /f >nul 2>&1
reg unload HKLM\ELISH_SYS >nul
goto :end
:bad_unload
echo STOP: offline registry hive could not be unloaded.
:end
