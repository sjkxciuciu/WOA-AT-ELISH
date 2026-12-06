@echo off
setlocal EnableExtensions
set "ESP_OFF=145549688832"
set "WIN_OFF=146086559744"
rawdisk find 61880320 > X:\elish\wifi-target-find.txt || exit /b 1
find "PhysicalDrive0: 4096-byte sectors, 61880320 LBAs  <== match" X:\elish\wifi-target-find.txt >nul || exit /b 1
diskpart /s X:\elish\dp-check.txt > X:\elish\wifi-target-check.log || exit /b 1
find "%ESP_OFF%" X:\elish\wifi-target-check.log >nul || exit /b 1
find "%WIN_OFF%" X:\elish\wifi-target-check.log >nul || exit /b 1
diskpart /s X:\elish\dp-letters.txt > X:\elish\wifi-target-letters.log || exit /b 1
if not exist W:\Windows\System32\ntoskrnl.exe exit /b 1
if not exist W:\ElishDrivers\WiFi\pkg\qcwlan6800sc8180.inf exit /b 1
exit /b 0
