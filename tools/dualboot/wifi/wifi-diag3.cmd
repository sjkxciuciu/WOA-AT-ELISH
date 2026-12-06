@echo off
rem elish: Wi-Fi Code 10 detail dump.  Everything goes to S:\elish\result.txt
rem on the esp, which the PC reads back with v163+ "fastboot get_staged" -
rem no screen photos needed.  Read-only for the Windows partition.
cd /d X:\elish
set ESP_OFF=145549688832
set WIN_OFF=146086559744
set R=S:\elish\result.txt

rawdisk find 61880320 > X:\elish\find.txt
find "PhysicalDrive0: 4096-byte sectors, 61880320 LBAs  <== match" X:\elish\find.txt >nul || goto :bad_disk
diskpart /s X:\elish\dp-check.txt > X:\elish\dp-check.log
find "%ESP_OFF%" X:\elish\dp-check.log >nul || goto :bad_disk
find "%WIN_OFF%" X:\elish\dp-check.log >nul || goto :bad_disk
diskpart /s X:\elish\dp-letters.txt > X:\elish\dp-letters.log
if not exist W:\Windows\System32\ntoskrnl.exe goto :bad_win
if not exist S:\elish mkdir S:\elish

echo ==== elish wifi diag3 ==== > %R%
set L=W:\Windows\System32\winevt\Logs

echo ---- 1. qcwlan events (System.evtx, newest 8, XML with EventData/Binary) ---- >> %R%
wevtutil qe "%L%\System.evtx" /lf:true /rd:true /c:8 /f:xml /q:"*[System[Provider[@Name='qcwlan']]]" >> %R% 2>&1
echo. >> %R%

echo ---- 2. Kernel-PnP 400/410/411/420/430 for the Wi-Fi device (XML, newest 8) ---- >> %R%
wevtutil qe "%L%\Microsoft-Windows-Kernel-PnP%%4Configuration.evtx" /lf:true /rd:true /c:40 /f:xml > X:\elish\pnp.xml 2>&1
type X:\elish\pnp.xml | find /i "VEN_17CB&DEV_1101" >> %R%
echo. >> %R%

echo ---- 3. WLAN-AutoConfig operational (newest 6, text) ---- >> %R%
wevtutil qe "%L%\Microsoft-Windows-WLAN-AutoConfig%%4Operational.evtx" /lf:true /rd:true /c:6 /f:text >> %R% 2>&1

reg load HKLM\ESYS W:\Windows\System32\config\SYSTEM >nul || goto :bad_reg
set S=HKLM\ESYS\ControlSet001
echo ---- 4. Enum entry of the Wi-Fi device ---- >> %R%
reg query "%S%\Enum\PCI\VEN_17CB&DEV_1101&SUBSYS_010817CB&REV_01" /s >> %R% 2>&1
echo ---- 5. driver (Class) key of qcwlan ---- >> %R%
for /f "delims=" %%k in ('reg query "%S%\Control\Class\{4d36e972-e325-11ce-bfc1-08002be10318}" /s /f qcwlan /d 2^>nul ^| find "HKEY_"') do reg query "%%k" /s >> %R% 2>&1
echo ---- 6. qcwlan / vwifibus service keys ---- >> %R%
reg query "%S%\Services\qcwlan" /s >> %R% 2>&1
reg query "%S%\Services\vwifibus" /s >> %R% 2>&1
reg unload HKLM\ESYS >nul

echo ---- 7. firmware / driver files in System32\drivers ---- >> %R%
dir W:\Windows\System32\drivers\qcwlan* W:\Windows\System32\drivers\wlanfw* W:\Windows\System32\drivers\m3.bin W:\Windows\System32\drivers\bdwlan* W:\Windows\System32\drivers\vwifibus.sys >> %R% 2>&1
echo ---- 8. setupapi.dev.log lines mentioning qcwlan / 17CB ---- >> %R%
type W:\Windows\INF\setupapi.dev.log | find /i "qcwlan" >> %R% 2>&1
type W:\Windows\INF\setupapi.dev.log | find /i "DEV_1101" >> %R% 2>&1
echo ==== end ==== >> %R%

for %%f in (%R%) do echo ==== diag3 done: %%~zf bytes in %R%.  Hold power to go back to Android. ====
goto :end

:bad_disk
echo ==== STOP: disk 0 / partition offsets do not match, nothing read ====
goto :end
:bad_win
echo ==== STOP: W: has no Windows ====
goto :end
:bad_reg
echo ==== STOP: could not load the offline SYSTEM hive ====
goto :end
:end
