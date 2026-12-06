@echo off
rem elish agent WinPE: run S:\elish\run.cmd (put there from the PC with v169
rem "fastboot stage run.cmd" + "fastboot getvar put-run"), write everything
rem to S:\elish\result.txt (read back with "fastboot get_staged"), then reboot
rem back to Android by itself.  Same disk checks as bt-install.cmd.
cd /d X:\elish
rem Layout of the 10-30 one-click install: Android 100 GiB, esp 35, win 36.
set ESP_OFF=118380036096
set WIN_OFF=118916907008

rawdisk find 61880320 > X:\elish\find.txt
find "PhysicalDrive0: 4096-byte sectors, 61880320 LBAs  <== match" X:\elish\find.txt >nul || goto :bad_disk
diskpart /s X:\elish\dp-check.txt > X:\elish\dp-check.log
find "%ESP_OFF%" X:\elish\dp-check.log >nul || goto :bad_disk
find "%WIN_OFF%" X:\elish\dp-check.log >nul || goto :bad_disk
diskpart /s X:\elish\dp-letters.txt > X:\elish\dp-letters.log
if not exist S:\elish mkdir S:\elish
if not exist S:\elish\run.cmd goto :no_run

rem Take the job off the esp first, so a crash cannot make it run again.
copy /y S:\elish\run.cmd X:\elish\run.cmd >nul
del S:\elish\run.cmd
del S:\elish\result.txt 2>nul
>> S:\elish\result.txt echo ==== agent: run.cmd start ====
rem Straight to the esp, so a job that hangs still leaves what it printed.
rem Each line is echoed on screen too, to show progress.
call X:\elish\run.cmd >> S:\elish\result.txt 2>&1
>> S:\elish\result.txt echo ==== agent: done ====
goto :reboot

:no_run
>> S:\elish\result.txt echo ==== agent: no run.cmd on the esp ====
goto :reboot
:bad_disk
echo ==== STOP: disk 0 / partition offsets do not match, nothing written ====
:reboot
rem "wpeutil reboot" bugchecks on this port, so the user resets by hand.
echo ==== agent finished.  Hold power 10-15 s (cable connected) ====
