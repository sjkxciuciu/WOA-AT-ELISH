rem Back to a state that boots: all cores, qcpep off.  Also proves boot-pe works.
bcdedit /store S:\EFI\Microsoft\Boot\BCD /deletevalue {default} numproc
bcdedit /store S:\EFI\Microsoft\Boot\BCD /enum {default}
reg load HKLM\ESYS W:\Windows\System32\config\SYSTEM
reg add HKLM\ESYS\ControlSet001\Services\qcpep /v Start /t REG_DWORD /d 4 /f
reg query HKLM\ESYS\ControlSet001\Services\qcpep /v Start
reg unload HKLM\ESYS
echo safe-state done
rem Flush the volumes before the user cuts power (file system caches).
fsutil volume dismount W:
fsutil volume dismount S:
echo step done > con
