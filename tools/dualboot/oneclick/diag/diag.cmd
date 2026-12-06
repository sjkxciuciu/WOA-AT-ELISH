@echo off
rem elish one-click DIAG (WinPE side).  Finds the esp / win partitions the
rem one-click installer made, collects the Windows logs into \elish\result.txt
rem on the esp (the PC reads it with "fastboot get_staged"), and sets up logging
rem for the next Windows boot.  Mode from the PC: "fastboot getvar arg:M=<mode>"
rem   M=log   collect + turn on boot logging (ntbtlog.txt) and small crash dumps
rem   M=nobl  same, and disable the backlight driver elishbl (Start=4)
rem   M=bl    same, and enable elishbl again (Start=3)
rem Writes only: esp \elish\result.txt, the BCD bootlog flag, and in the offline
rem SYSTEM hive CrashControl and (nobl/bl) elishbl Start.  No partition changes.
setlocal enabledelayedexpansion
cd /d X:\elish
set ARG_M=log
elisharg X:\elish\arg.cmd >nul 2>&1 && call X:\elish\arg.cmd
echo ==== elish DIAG, mode %ARG_M% ====

rem esp / win partition numbers: gptsplit finds them by name (the size argument
rem does not matter for that, and plan never writes).
gptsplit plan auto 32 X:\elish\gpt.cmd > X:\elish\gpt.log
call X:\elish\gpt.cmd
if not defined ESP_NUM goto :no_part
echo [disk] esp = partition %ESP_NUM%, win = partition %WIN_NUM%
diskpart /s X:\elish\dp-rescan.txt > nul
(echo select disk 0& echo select partition %WIN_NUM%& echo assign letter=W noerr& echo select partition %ESP_NUM%& echo assign letter=S noerr) > X:\elish\dp-assign.txt
diskpart /s X:\elish\dp-assign.txt > X:\elish\dp-assign.log
if not exist W:\Windows\System32\ntoskrnl.exe goto :no_win
if not exist S:\EFI\Microsoft\Boot\BCD goto :no_esp
mkdir S:\elish 2>nul
set R=S:\elish\result.txt

> %R% echo ===== elish DIAG %DATE% %TIME% mode %ARG_M% =====
type X:\elish\gpt.log >> %R%
echo ===== install log (W:\elish\log.txt) ===== >> %R%
if exist W:\elish\log.txt type W:\elish\log.txt >> %R%
echo ===== first-boot script log (wifi-install.log) ===== >> %R%
if exist W:\elish\wifi-install.log type W:\elish\wifi-install.log >> %R%
echo ===== boot driver log (ntbtlog.txt, only after a boot with logging on) ===== >> %R%
if exist W:\Windows\ntbtlog.txt (dir W:\Windows\ntbtlog.txt >> %R% & type W:\Windows\ntbtlog.txt >> %R%) else (echo none >> %R%)
echo ===== crash / unexpected shutdown events ===== >> %R%
wevtutil qe W:\Windows\System32\winevt\Logs\System.evtx /lf:true /c:10 /rd:true /f:text /q:"*[System[(EventID=41 or EventID=1001 or EventID=6008 or EventID=6005 or EventID=6006)]]" >> %R% 2>&1
echo ===== System log: last 80 errors / warnings ===== >> %R%
wevtutil qe W:\Windows\System32\winevt\Logs\System.evtx /lf:true /c:80 /rd:true /f:text /q:"*[System[(Level=1 or Level=2 or Level=3)]]" >> %R% 2>&1
echo ===== Application log: crashes / hangs ===== >> %R%
wevtutil qe W:\Windows\System32\winevt\Logs\Application.evtx /lf:true /c:20 /rd:true /f:text /q:"*[System[(EventID=1000 or EventID=1001 or EventID=1002)]]" >> %R% 2>&1
echo ===== setup errors (Panther) ===== >> %R%
for %%F in (W:\Windows\Panther\setuperr.log W:\Windows\Panther\UnattendGC\setuperr.log W:\Windows\Panther\UnattendGC\setupact.log) do if exist %%F (echo ---- %%F >> %R% & type %%F >> %R%)
echo ===== files ===== >> %R%
dir W:\Windows\Minidump W:\Windows\MEMORY.DMP W:\pagefile.sys >> %R% 2>&1
dir W:\Windows\System32\drivers\elish*.sys W:\Windows\System32\drivers\nt36xxx.sys W:\Windows\System32\drivers\qcwlan*.sys >> %R% 2>&1
dir W:\Windows\System32\winevt\Logs\System.evtx W:\Windows\System32\config\SYSTEM >> %R% 2>&1
echo ===== boot configuration ===== >> %R%
bcdedit /store S:\EFI\Microsoft\Boot\BCD /enum all >> %R% 2>&1

rem ---- logging for the next boot, plus the backlight switch ----
echo ===== changes made by this DIAG ===== >> %R%
bcdedit /store S:\EFI\Microsoft\Boot\BCD /set {default} bootlog yes >> %R% 2>&1
reg load HKLM\ESYS W:\Windows\System32\config\SYSTEM >> %R% 2>&1
set S=HKLM\ESYS\ControlSet001
echo ---- services before >> %R%
for %%V in (elishbl elishbt nt36xxx qcwlan) do reg query "%S%\Services\%%V" /v Start >> %R% 2>&1
reg query "%S%\Control\CrashControl" >> %R% 2>&1
reg add "%S%\Control\CrashControl" /v CrashDumpEnabled /t REG_DWORD /d 3 /f >> %R% 2>&1
reg add "%S%\Control\CrashControl" /v AutoReboot /t REG_DWORD /d 0 /f >> %R% 2>&1
if /i "%ARG_M%"=="nobl" reg add "%S%\Services\elishbl" /v Start /t REG_DWORD /d 4 /f >> %R% 2>&1
if /i "%ARG_M%"=="bl" reg add "%S%\Services\elishbl" /v Start /t REG_DWORD /d 3 /f >> %R% 2>&1
echo ---- elishbl after >> %R%
reg query "%S%\Services\elishbl" /v Start >> %R% 2>&1
reg unload HKLM\ESYS >> %R% 2>&1
echo ===== end ===== >> %R%
dir %R%
echo ==== DIAG DONE: logs saved, boot logging is on ====
goto :end

:no_part
echo ==== STOP: no esp / win partition (Windows not installed by the one-click package?) ====
type X:\elish\gpt.log
goto :end
:no_win
echo ==== STOP: win partition %WIN_NUM% has no Windows ====
type X:\elish\dp-assign.log
goto :end
:no_esp
echo ==== STOP: esp partition %ESP_NUM% has no boot files ====
type X:\elish\dp-assign.log
goto :end
:end
rem Flush W: and S: before the power cut (same as the installer).
for %%V in (W S) do if exist %%V:\ fsutil volume dismount %%V:
echo ==== agent finished.  Hold power 10-15 s (cable connected) ====
