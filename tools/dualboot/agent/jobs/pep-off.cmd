rem Rollback for GPU Stage 1: disable qcpep (Start=4) so Windows boots without
rem it, and drop a pending elishfix service.
type W:\elish\fix.log
dir W:\Windows\Minidump W:\Windows\LiveKernelReports
reg load HKLM\ESYS W:\Windows\System32\config\SYSTEM
rem Keep the next blue screen on screen (no auto reboot), with parameters.
reg add "HKLM\ESYS\ControlSet001\Control\CrashControl" /v AutoReboot /t REG_DWORD /d 0 /f
reg add "HKLM\ESYS\ControlSet001\Control\CrashControl" /v DisplayParameters /t REG_DWORD /d 1 /f
reg query "HKLM\ESYS\ControlSet001\Services\qcpep"
reg query "HKLM\ESYS\ControlSet001\Enum\ACPI\QCOM2519" /s /v Driver
reg add "HKLM\ESYS\ControlSet001\Services\qcpep" /v Start /t REG_DWORD /d 4 /f
reg delete "HKLM\ESYS\ControlSet001\Services\elishfix" /f
reg query "HKLM\ESYS\ControlSet001\Services\qcpep" /v Start
reg unload HKLM\ESYS
rem Flush the volumes before the user cuts power (file system caches).
fsutil volume dismount W:
fsutil volume dismount S:
echo step done > con
