@echo off
rem elish: install touch driver v8 (Wi-Fi SMMU/PCIe diagnostics in the poll
rem thread) and show the ElishW* values the last Windows boot recorded.
rem Reusable: run, boot Windows (wait ~2 min), run again.  Writes only to
rem disk 0 partition 36 (driver file, DriverVersion, W:\ElishDrivers\wdiag).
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
if not exist W:\ElishDrivers mkdir W:\ElishDrivers
set LOG=W:\ElishDrivers\wdiag-last.txt
echo ==== ElishW values from the last Windows boot ==== > %LOG%
reg query "%S%\Enum\ACPI\NTTS3652\1\Device Parameters" | find "ElishW" >> %LOG%
reg query "%S%\Enum\ACPI\NTTS3652\1\Device Parameters" /v ElishBootCount | find "REG_" >> %LOG%
echo --- qcwlan device >> %LOG%
reg query "%S%\Enum\PCI" /s /v ConfigFlags | find /i "VEN_17CB" >> %LOG%
reg query "%S%\Services\qcwlan" /v Start | find "REG_" >> %LOG%
type %LOG%
copy /y %LOG% W:\ElishDrivers\wdiag-%RANDOM%.txt >nul

copy /y X:\elish\touch\nt36xxx.sys W:\Windows\System32\drivers\nt36xxx.sys >nul || goto :bad_copy
reg add "%S%\Control\Class\{745a17a0-74d3-11d0-b6fe-00a0c90f57da}\0099" /v DriverVersion /t REG_SZ /d "26.10.26.8" /f >nul
reg unload HKLM\ESYS >nul
echo ==== touch driver v8 installed (wifi diag) ====
goto :end

:bad_disk
echo ==== STOP: disk 0 / partition offsets do not match, nothing written ====
goto :end
:bad_win
echo ==== STOP: W: has no Windows ====
goto :end
:bad_copy
reg unload HKLM\ESYS >nul
echo ==== STOP: copy to W: failed ====
goto :end
:bad_reg
echo ==== STOP: could not load the offline SYSTEM hive ====
goto :end
:end
