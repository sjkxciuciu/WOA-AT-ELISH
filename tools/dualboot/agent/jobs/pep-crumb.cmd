rem Breadcrumb qcpep: swap in the patched driver (bars on screen show how far
rem DeviceAdd got) and turn it on.  The original stays in W:\elish\qcpep.orig.
rem Undo: jobs\pep-off.cmd keeps it from loading.
set F=W:\Windows\System32\DriverStore\FileRepository\qcpep.wd8250.inf_arm64_5946bbfc6d49db89
if not exist %F%\qcpep8250.sys (echo driver store path missing & goto :end)
if not exist W:\elish\qcpep.orig copy /y %F%\qcpep8250.sys W:\elish\qcpep.orig
copy /y X:\elish\pepc\qcpep8250.sys %F%\qcpep8250.sys
dir %F%\qcpep8250.sys
reg load HKLM\ESYS W:\Windows\System32\config\SYSTEM
reg add HKLM\ESYS\ControlSet001\Services\qcpep /v Start /t REG_DWORD /d 0 /f
reg query HKLM\ESYS\ControlSet001\Services\qcpep /v Start
reg unload HKLM\ESYS
echo pep-crumb staged
:end
rem Flush the volumes before the user cuts power (file system caches).
fsutil volume dismount W:
fsutil volume dismount S:
echo step done > con
