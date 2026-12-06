@echo off
rem elish: every NDIS miniport (qcwlan, WAN miniports, KDNIC) fails to start
rem with 0xC00000E5, so look at the network stack itself.  Read-only.
rem Three short pages, 60 s each (no keyboard on the tablet).
cd /d X:\elish
set ESP_OFF=145549688832
set WIN_OFF=146086559744

rawdisk find 61880320 > X:\elish\find.txt
find "PhysicalDrive0: 4096-byte sectors, 61880320 LBAs  <== match" X:\elish\find.txt >nul || goto :bad_disk
diskpart /s X:\elish\dp-check.txt > X:\elish\dp-check.log
find "%ESP_OFF%" X:\elish\dp-check.log >nul || goto :bad_disk
find "%WIN_OFF%" X:\elish\dp-check.log >nul || goto :bad_disk
diskpart /s X:\elish\dp-letters.txt > X:\elish\dp-letters.log
if not exist W:\Windows\System32\ntoskrnl.exe goto :bad_win
reg load HKLM\ESYS W:\Windows\System32\config\SYSTEM >nul || goto :bad_reg
set S=HKLM\ESYS\ControlSet001

cls
echo ==== PAGE 1/3  boot debug settings + network services ====
bcdedit /store S:\EFI\Microsoft\Boot\BCD /enum {default} | find /i "debug"
bcdedit /store S:\EFI\Microsoft\Boot\BCD /enum {dbgsettings} | find /i "type"
for %%v in (NetSetupSvc ndis NDIS ndiswan kdnic tcpip netio BFE WFPLWFS nsi Dhcp WlanSvc vwifibus qcwlan) do (
  for /f "tokens=3" %%a in ('reg query "%S%\Services\%%v" /v Start 2^>nul ^| find "Start"') do echo   %%v Start=%%a
)
reg query "%S%\Services\kdnic" /v ImagePath 2>nul | find "ImagePath"
echo ==== PAGE 1/3 end, next page in 60 s ====
ping -n 61 127.0.0.1 >nul

cls
echo ==== PAGE 2/3  network setup state ====
echo --- NetworkSetup2\Interfaces (one line per interface NetSetup created):
reg query "%S%\Control\NetworkSetup2\Interfaces" 2>nul | find /c "Interfaces\"
echo --- Network\{4D36E972} adapters known to NetCfg:
reg query "%S%\Control\Network\{4D36E972-E325-11CE-BFC1-08002BE10318}" 2>nul | find /c "}\"
echo --- Network\{4D36E975} protocols (tcpip, ms_ndisuio ...):
reg query "%S%\Control\Network\{4D36E975-E325-11CE-BFC1-08002BE10318}" 2>nul | find /c "}\"
echo --- Network\Config binary present:
reg query "%S%\Control\Network" /v Config 2>nul | find /c "Config"
echo --- Class\{4D36E972} entries (NetCfgInstanceId / NetLuidIndex of the first 4):
for %%k in (0000 0001 0002 0003) do (
  reg query "%S%\Control\Class\{4D36E972-E325-11CE-BFC1-08002BE10318}\%%k" /v DriverDesc 2>nul | find "DriverDesc"
  reg query "%S%\Control\Class\{4D36E972-E325-11CE-BFC1-08002BE10318}\%%k" /v NetLuidIndex 2>nul | find "NetLuidIndex"
)
echo ==== PAGE 2/3 end, next page in 60 s ====
ping -n 61 127.0.0.1 >nul

cls
echo ==== PAGE 3/3  setup logs ====
dir W:\Windows\Logs\NetSetup 2>nul | find /i ".etl"
echo --- Panther setupact.log lines with NetSetup + error (count):
type W:\Windows\Panther\setupact.log 2>nul | find /i "netsetup" | find /i "error" | find /c /v ""
echo --- Panther setuperr.log size:
dir W:\Windows\Panther\setuperr.log 2>nul | find /i "setuperr"
echo --- event log files for NDIS / NetSetup / WLAN:
dir /b W:\Windows\System32\winevt\Logs 2>nul | find /i "ndis"
dir /b W:\Windows\System32\winevt\Logs 2>nul | find /i "netsetup"
dir /b W:\Windows\System32\winevt\Logs 2>nul | find /i "wlan"
reg unload HKLM\ESYS >nul
echo ==== end ====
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
