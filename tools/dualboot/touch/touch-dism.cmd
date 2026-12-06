@echo off
rem elish: touchdiag3 showed nt36xxx absent from the W: driver store although
rem DISM exited 0.  Run the import again with its output on screen (no cls)
rem and list the third-party drivers, so one photo shows why.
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
mkdir W:\elish\scratch 2>nul

echo ==== package on X: ====
dir /b X:\elish\touch
echo ==== dism add-driver (output follows) ====
dism /English /image:W:\ /add-driver /driver:X:\elish\touch\nt36xxx.inf /forceunsigned /scratchdir:W:\elish\scratch
echo [dism exit code %errorlevel%]
echo ==== third-party drivers in W: ====
dism /English /image:W:\ /get-drivers /format:table /scratchdir:W:\elish\scratch | find /i ".inf"
echo ==== end ====
goto :end

:bad_disk
echo ==== STOP: disk 0 / partition offsets do not match, nothing written ====
goto :end
:bad_win
echo ==== STOP: W: has no Windows ====
goto :end
:end
