@echo off
rem Run only in the elish WinPE image. Copy the signed, matching ARM64 Wi-Fi
rem package to the installed Windows partition; do not change its driver store.
cd /d X:\elish
set ESP_OFF=145549688832
set WIN_OFF=146086559744

rawdisk find 61880320 > X:\elish\wifi-find.txt
find "PhysicalDrive0: 4096-byte sectors, 61880320 LBAs  <== match" X:\elish\wifi-find.txt >nul || goto :bad_disk
diskpart /s X:\elish\dp-check.txt > X:\elish\wifi-dp-check.log
find "%ESP_OFF%" X:\elish\wifi-dp-check.log >nul || goto :bad_disk
find "%WIN_OFF%" X:\elish\wifi-dp-check.log >nul || goto :bad_disk
diskpart /s X:\elish\dp-letters.txt > X:\elish\wifi-dp-letters.log
if not exist W:\Windows\System32\ntoskrnl.exe goto :bad_win
if not exist X:\elish\wifi\pkg\qcwlan6800sc8180.inf goto :bad_pkg

if not exist W:\ElishDrivers\WiFi\pkg mkdir W:\ElishDrivers\WiFi\pkg
xcopy X:\elish\wifi\pkg\* W:\ElishDrivers\WiFi\pkg\ /E /I /Y > X:\elish\wifi-copy.log
if errorlevel 1 goto :bad_copy
copy /y X:\elish\wifi\install-wifi.cmd W:\ElishDrivers\WiFi\install-wifi.cmd >nul || goto :bad_copy
echo Wi-Fi package staged at W:\ElishDrivers\WiFi
echo In Windows, open ElishDrivers\WiFi on the system drive and run
echo install-wifi.cmd as Administrator.
goto :end

:bad_disk
echo STOP: disk layout does not match; nothing copied.
goto :end
:bad_win
echo STOP: the Windows partition is not mounted at W:.
goto :end
:bad_pkg
echo STOP: Wi-Fi driver package is missing from WinPE.
goto :end
:bad_copy
echo STOP: copying the Wi-Fi driver failed.
:end
