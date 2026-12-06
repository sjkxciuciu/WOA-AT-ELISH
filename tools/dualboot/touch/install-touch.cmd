@echo off
rem elish: install the NT36523 touch driver into the Windows on partition 36
rem and turn on test signing in the BCD on partition 35.  Same disk checks as
rem install.cmd: nothing is written unless disk 0 is LUN0 and partitions
rem 35/36 sit at the 2026-10-25 GPT offsets.
setlocal enabledelayedexpansion
cd /d X:\elish
set ESP_OFF=145549688832
set WIN_OFF=146086559744
echo ==== elish touch driver install ====

rawdisk find 61880320 > X:\elish\find.txt
find "PhysicalDrive0: 4096-byte sectors, 61880320 LBAs  <== match" X:\elish\find.txt >nul || goto :bad_disk
diskpart /s X:\elish\dp-check.txt > X:\elish\dp-check.log
find "%ESP_OFF%" X:\elish\dp-check.log >nul || goto :bad_disk
find "%WIN_OFF%" X:\elish\dp-check.log >nul || goto :bad_disk
echo [check] disk 0 = LUN0, partitions 35/36 at the planned offsets

diskpart /s X:\elish\dp-letters.txt > X:\elish\dp-letters.log
if not exist W:\Windows\System32\ntoskrnl.exe goto :bad_win
if not exist S:\EFI\Microsoft\Boot\BCD goto :bad_esp
set LOG=W:\elish\log.txt
echo ---- touch install %DATE% %TIME% >> %LOG%

echo [bcd] testsigning on
bcdedit /store S:\EFI\Microsoft\Boot\BCD /set {default} testsigning on >> %LOG%
if errorlevel 1 goto :bad_bcd
bcdedit /store S:\EFI\Microsoft\Boot\BCD /enum {default} > X:\elish\bcd.txt
find /i "testsigning" X:\elish\bcd.txt
find /i "testsigning" X:\elish\bcd.txt >> %LOG%

echo [dism] adding nt36xxx touch driver
dism /image:W:\ /add-driver /driver:X:\elish\touch\nt36xxx.inf /forceunsigned /scratchdir:W:\elish\scratch >> %LOG%
if errorlevel 1 goto :bad_dism
dism /image:W:\ /get-drivers /scratchdir:W:\elish\scratch > X:\elish\drivers.txt
find /i "nt36xxx" X:\elish\drivers.txt
echo touch driver added >> %LOG%
echo ==== TOUCH DONE: test signing on, nt36xxx staged in W:\Windows ====
goto :end

:bad_disk
echo ==== STOP: disk 0 / partition offsets do not match, nothing written ====
type X:\elish\dp-check.log
goto :end
:bad_win
echo ==== STOP: W: has no Windows ====
type X:\elish\dp-letters.log
goto :end
:bad_esp
echo ==== STOP: S: has no BCD ====
type X:\elish\dp-letters.log
goto :end
:bad_bcd
echo ==== STOP: bcdedit failed ====
goto :end
:bad_dism
echo ==== STOP: dism add-driver failed, see W:\elish\log.txt ====
goto :end
:end
echo ==== end ====
