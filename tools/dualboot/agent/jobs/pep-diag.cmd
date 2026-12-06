rem GPU Stage 1 diagnosis (run with the agent WinPE booted from the UEFI under
rem test): the DSDT names the UEFI patched (SOSI...), then disable qcpep so
rem the next Windows boot survives and saves the crash dump / event 1001.
X:\elish\acpiname.exe
type W:\elish\fix.log
reg load HKLM\ESYS W:\Windows\System32\config\SYSTEM
reg query "HKLM\ESYS\ControlSet001\Services\qcpep"
reg query "HKLM\ESYS\ControlSet001\Control\CrashControl"
reg add "HKLM\ESYS\ControlSet001\Services\qcpep" /v Start /t REG_DWORD /d 4 /f
reg delete "HKLM\ESYS\ControlSet001\Services\elishfix" /f
reg unload HKLM\ESYS
dir W:\Windows\Minidump W:\Windows\MEMORY.DMP W:\pagefile.sys
rem Flush the esp before the user cuts power (FAT cache).
fsutil volume dismount S:
echo step done > con
