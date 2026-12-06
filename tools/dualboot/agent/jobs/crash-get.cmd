rem Copy the newest kernel minidump to S:\elish\crash.dmp for "getvar
rem pick:crash.dmp" + get_staged (UEFI gpuv3+), and show all dump headers.
for %%D in (W:\Windows\Minidump\*.dmp) do X:\elish\acpiname.exe -dump %%D
set NEWEST=
for /f "delims=" %%D in ('dir /b /o-d W:\Windows\Minidump\*.dmp') do if not defined NEWEST set NEWEST=%%D
echo newest: %NEWEST%
copy /y /b W:\Windows\Minidump\%NEWEST% S:\elish\crash.dmp
dir S:\elish
rem Flush the esp before the user cuts power (FAT cache).
fsutil volume dismount S:
echo step done > con
rem Unattended cycle: reboot to Android by itself (volumes already dismounted).  Old note:
rem wpeutil reboot bugchecked on this port; the bugcheck resets the SoC, which also gets
rem the tablet back to Android, so either way no long-press is needed.
rem 2026-11-15: wpeutil reboot removed.  It bugchecks WinPE and the tablet then stays on
rem the bluescreen (no watchdog in WinPE), so the user must long-press anyway.  The WinPE
rem BCD (BCD.v37) has no testsigning, so a test-signed PSCI reset driver will not load.
