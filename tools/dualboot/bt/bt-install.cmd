@echo off
rem elish: install elishbt.sys (QCA6390 Bluetooth UART transport) by writing
rem the offline registry directly (DISM add-driver fails in this WinPE; same
rem method as touch-manual.cmd), and put the stock elish Wi-Fi board data
rem (bdwlan.*) next to the Huawei Windows Wi-Fi firmware.  Reusable: every run
rem first writes the last boot's ElishBt* status to S:\elish\result.txt (read
rem back with v163+ "fastboot get_staged"), then (re)installs.
cd /d X:\elish
set ESP_OFF=145549688832
set WIN_OFF=146086559744
set SYSCLASS={4d36e97d-e325-11ce-bfc1-08002be10318}
set R=S:\elish\result.txt

rawdisk find 61880320 > X:\elish\find.txt
find "PhysicalDrive0: 4096-byte sectors, 61880320 LBAs  <== match" X:\elish\find.txt >nul || goto :bad_disk
diskpart /s X:\elish\dp-check.txt > X:\elish\dp-check.log
find "%ESP_OFF%" X:\elish\dp-check.log >nul || goto :bad_disk
find "%WIN_OFF%" X:\elish\dp-check.log >nul || goto :bad_disk
diskpart /s X:\elish\dp-letters.txt > X:\elish\dp-letters.log
if not exist W:\Windows\System32\ntoskrnl.exe goto :bad_win
if not exist S:\elish mkdir S:\elish

reg load HKLM\ESYS W:\Windows\System32\config\SYSTEM >nul || goto :bad_reg
set S=HKLM\ESYS\ControlSet001
set E=%S%\Enum\ACPI\ELSH0B10\1
set C=%S%\Control\Class\%SYSCLASS%\9999

rem ---- report on the previous Windows boot ----
>> %R% echo ==== bt-install report ====
>> %R% echo ---- Enum\ACPI\ELSH0B10 ----
reg query "%S%\Enum\ACPI\ELSH0B10" /s >> %R% 2>&1
>> %R% echo ---- BTHX child / BthMini (Enum\ELISHBT) ----
reg query "%S%\Enum\ELISHBT" /s >> %R% 2>&1
>> %R% echo ---- Services\elishbt ----
reg query "%S%\Services\elishbt" /s >> %R% 2>&1
>> %R% echo ---- Wi-Fi bdwlan.elf size ----
for %%f in (W:\Windows\System32\drivers\bdwlan.elf) do >> %R% echo %%~zf
>> %R% echo ---- Kernel-PnP 411 newest 6 ----
wevtutil qe "W:\Windows\System32\winevt\Logs\Microsoft-Windows-Kernel-PnP%%4Configuration.evtx" /lf:true /rd:true /c:6 /f:text /q:"*[System[EventID=411]]" >> %R% 2>&1

rem ---- install ----
copy /y X:\elish\bt\elishbt.sys W:\Windows\System32\drivers\elishbt.sys >nul || goto :bad_copy
copy /y X:\elish\bt\htbtfw20.tlv W:\Windows\System32\drivers\htbtfw20.tlv >nul || goto :bad_copy
copy /y X:\elish\bt\htnv20.bin W:\Windows\System32\drivers\htnv20.bin >nul || goto :bad_copy
copy /y X:\elish\bt\elishbt.inf W:\Windows\INF\oem98.inf >nul || goto :bad_copy

reg add "%S%\Services\elishbt" /v Type /t REG_DWORD /d 1 /f >nul
reg add "%S%\Services\elishbt" /v Start /t REG_DWORD /d 3 /f >nul
reg add "%S%\Services\elishbt" /v ErrorControl /t REG_DWORD /d 1 /f >nul
reg add "%S%\Services\elishbt" /v ImagePath /t REG_EXPAND_SZ /d "\SystemRoot\System32\drivers\elishbt.sys" /f >nul
reg add "%S%\Services\elishbt" /v DisplayName /t REG_SZ /d "elish QCA6390 Bluetooth transport" /f >nul
reg add "%S%\Services\elishbt\Parameters\Wdf" /v KmdfLibraryVersion /t REG_SZ /d 1.15 /f >nul

reg add "%C%" /v DriverDesc /t REG_SZ /d "QCA6390 Bluetooth UART transport (elish)" /f >nul
reg add "%C%" /v ProviderName /t REG_SZ /d "elish port" /f >nul
reg add "%C%" /v DriverVersion /t REG_SZ /d "26.10.28.11" /f >nul
reg add "%C%" /v DriverDate /t REG_SZ /d "10-26-2026" /f >nul
reg add "%C%" /v MatchingDeviceId /t REG_SZ /d "acpi\elsh0b10" /f >nul
reg add "%C%" /v InfPath /t REG_SZ /d "oem98.inf" /f >nul
reg add "%C%" /v InfSection /t REG_SZ /d "ElishBt.NT" /f >nul
reg add "%C%" /v ElishBtFwDir /t REG_SZ /d "C:\Windows\System32\drivers" /f >nul

reg add "%E%" /v Service /t REG_SZ /d elishbt /f >nul
reg add "%E%" /v Class /t REG_SZ /d System /f >nul
reg add "%E%" /v ClassGUID /t REG_SZ /d %SYSCLASS% /f >nul
reg add "%E%" /v Driver /t REG_SZ /d %SYSCLASS%\9999 /f >nul
reg add "%E%" /v Mfg /t REG_SZ /d "Qualcomm (elish port)" /f >nul
reg add "%E%" /v DeviceDesc /t REG_SZ /d "QCA6390 Bluetooth UART transport (elish)" /f >nul
reg add "%E%" /v ConfigFlags /t REG_DWORD /d 0 /f >nul
rem Wi-Fi (qcwlan driver key, Class\{Net}\0009): allow 2.4 GHz channels 12/13
rem (EU/Spain; the Huawei INF ships Ch1213_options = 0).
reg add "%S%\Control\Class\{4d36e972-e325-11ce-bfc1-08002be10318}\0009" /v Ch1213_options /t REG_DWORD /d 1 /f >nul
rem Spain: without a country the FW stays in world mode 0x6c (no 5 GHz).
reg add "%S%\Control\Class\{4d36e972-e325-11ce-bfc1-08002be10318}\0009" /v CountryName /t REG_SZ /d ES /f >nul
reg unload HKLM\ESYS >nul

rem Wi-Fi firmware/board data: left as is (Huawei package).

>> %R% echo ---- System log: newest 15 critical/error ----
wevtutil qe "W:\Windows\System32\winevt\Logs\System.evtx" /lf:true /rd:true /c:15 /f:text /q:"*[System[(Level=1 or Level=2)]]" >> %R% 2>&1
>> %R% echo ==== bt-install: elishbt installed (Start=3), Wi-Fi country ES ====
echo ==== bt-install done: elishbt installed (Start=3), Wi-Fi country ES ====
echo ==== Hold power to go back to Android. ====
goto :end

:bad_disk
echo ==== STOP: disk 0 / partition offsets do not match, nothing written ====
goto :end
:bad_win
echo ==== STOP: W: has no Windows ====
goto :end
:bad_copy
echo ==== STOP: copy failed ====
>> %R% echo ==== bt-install FAILED (copy) ====
goto :end
:bad_reg
echo ==== STOP: could not load the offline SYSTEM hive ====
goto :end
:end
