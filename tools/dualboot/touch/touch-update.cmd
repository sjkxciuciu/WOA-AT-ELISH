@echo off
rem elish: refresh nt36xxx.sys (manual binding from touchbind stays) and show
rem everything the driver and PnP recorded.  Reusable: run, boot Windows and
rem touch the screen, run again.  Writes only to disk 0 partition 36.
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

copy /y X:\elish\touch\nt36xxx.sys W:\Windows\System32\drivers\nt36xxx.sys >nul || goto :bad_copy
reg load HKLM\ESYS W:\Windows\System32\config\SYSTEM >nul || goto :bad_reg
set S=HKLM\ESYS\ControlSet001
reg add "%S%\Control\Class\{745a17a0-74d3-11d0-b6fe-00a0c90f57da}\0099" /v DriverVersion /t REG_SZ /d "26.10.25.7" /f >nul

echo ==== elish touch v7 ====
echo --- NTTS3652\1
reg query "%S%\Enum\ACPI\NTTS3652\1" /v ConfigFlags | find "REG_"
reg query "%S%\Enum\ACPI\NTTS3652\1\Device Parameters" | find "Elish"
echo --- HID children: Service / ConfigFlags
reg query "%S%\Enum\HID\NTTS3652&Col01" /s /v Service | find "REG_"
reg query "%S%\Enum\HID\NTTS3652&Col01" /s /v ConfigFlags | find "REG_"
reg query "%S%\Enum\HID\NTTS3652&Col02" /s /v Service | find "REG_"
reg query "%S%\Enum\HID\NTTS3652&Col02" /s /v ConfigFlags | find "REG_"
reg query "%S%\Enum\HID\NTTS3652&Col03" /s /v Service | find "REG_"
reg query "%S%\Enum\HID\NTTS3652&Col03" /s /v ConfigFlags | find "REG_"
reg unload HKLM\ESYS >nul
dir W:\Windows\System32\drivers\nt36xxx.sys | find "nt36xxx"
echo ==== end ====
goto :end

:bad_disk
echo ==== STOP: disk 0 / partition offsets do not match, nothing written ====
goto :end
:bad_win
echo ==== STOP: W: has no Windows ====
goto :end
:bad_copy
echo ==== STOP: copy to W: failed ====
goto :end
:bad_reg
echo ==== STOP: could not load the offline SYSTEM hive ====
goto :end
:end
