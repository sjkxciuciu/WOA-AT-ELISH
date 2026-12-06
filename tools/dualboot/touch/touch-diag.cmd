@echo off
rem elish: touch diagnostics from WinPE.  First run on a W: without the v2
rem marker also stages the diagnostic driver (DriverVer 26.10.25.2); every run
rem prints what the installed Windows recorded about ACPI\NTTS3652.  Writes
rem only to disk 0 partitions 35/36 after the usual offset checks.
setlocal enabledelayedexpansion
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
set LOG=W:\elish\log.txt

rem v3: the earlier packages kept "NT$ARCH$" unstamped, so no models section
rem applied and NTTS3652 ended at ConfigFlags 0x40 (no driver).  Stage the
rem stamped package once and flag the device for reinstall (0x20) on boot.
if not exist W:\elish\touch-v3.marker (
  echo ---- touch diag driver v3 %DATE% %TIME% >> %LOG%
  dism /image:W:\ /add-driver /driver:X:\elish\touch\nt36xxx.inf /forceunsigned /scratchdir:W:\elish\scratch >> %LOG%
  if errorlevel 1 (
    echo [dism] add-driver FAILED
  ) else (
    echo diag driver v3 staged > W:\elish\touch-v3.marker
    echo [dism] driver 26.10.25.3 staged
    reg load HKLM\ESYS W:\Windows\System32\config\SYSTEM >nul
    reg add "HKLM\ESYS\ControlSet001\Enum\ACPI\NTTS3652\1" /v ConfigFlags /t REG_DWORD /d 0x20 /f >nul
    reg unload HKLM\ESYS >nul
    echo [reg] NTTS3652 ConfigFlags set to 0x20 (reinstall on next boot)
  )
) else (
  echo [dism] driver v3 already staged
)
dism /image:W:\ /get-drivers /format:table /scratchdir:W:\elish\scratch > X:\elish\drivers.txt

cls
echo ==== elish touch diag ====
reg load HKLM\ESYS W:\Windows\System32\config\SYSTEM >nul
echo --- Enum\ACPI\NTTS3652\1
reg query "HKLM\ESYS\ControlSet001\Enum\ACPI\NTTS3652\1" /v Service 2>&1 | find "REG_"
reg query "HKLM\ESYS\ControlSet001\Enum\ACPI\NTTS3652\1" /v Driver 2>&1 | find "REG_"
reg query "HKLM\ESYS\ControlSet001\Enum\ACPI\NTTS3652\1" /v ConfigFlags 2>&1 | find "REG_"
reg query "HKLM\ESYS\ControlSet001\Enum\ACPI\NTTS3652\1" /v UpperFilters 2>&1 | find "REG_"
echo --- Device Parameters (Elish*)
reg query "HKLM\ESYS\ControlSet001\Enum\ACPI\NTTS3652\1\Device Parameters" 2>&1 | find "Elish"
echo --- HID children
reg query "HKLM\ESYS\ControlSet001\Enum\HID" 2>&1 | find /i "NTTS3652"
echo --- Services\nt36xxx
reg query "HKLM\ESYS\ControlSet001\Services\nt36xxx" /v Start 2>&1 | find "REG_"
reg unload HKLM\ESYS >nul
echo --- driver store (nt36xxx)
find /i "nt36xxx" X:\elish\drivers.txt
echo --- setupapi.dev.log
find /c /i "ntts3652" W:\Windows\INF\setupapi.dev.log
find /i "nt36xxx.inf" W:\Windows\INF\setupapi.dev.log | find /i "oem"
rem (the "!!!" error-marker search was dropped: enabledelayedexpansion eats
rem the exclamation marks and find then reports an invalid parameter format)
echo ==== end of touch diag ====
goto :end

:bad_disk
echo ==== STOP: disk 0 / partition offsets do not match, nothing written ====
goto :end
:bad_win
echo ==== STOP: W: has no Windows ====
goto :end
:end
