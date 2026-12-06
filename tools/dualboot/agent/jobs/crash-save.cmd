rem Keep qcpep off and drop the one-shot service, so the next Windows boot
rem comes up and writes the last bugcheck to C:\Windows\Minidump.
type W:\elish\fix.log
reg load HKLM\ESYS W:\Windows\System32\config\SYSTEM
reg query "HKLM\ESYS\ControlSet001\Services\qcpep"
reg add "HKLM\ESYS\ControlSet001\Services\qcpep" /v Start /t REG_DWORD /d 4 /f
reg delete "HKLM\ESYS\ControlSet001\Services\elishfix" /f
reg unload HKLM\ESYS
rem Flush the esp before the user cuts power (FAT cache).
fsutil volume dismount S:
echo step done > con
