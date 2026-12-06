rem Before booting gpuv20 (MMU1 visible) again: make sure a bugcheck leaves a minidump,
rem move the old dumps away so a new one is unmistakable (the clock always says 2022/05/07),
rem and drop the Start=4 stub smmu-off.cmd left, so PnP installs qcsmmu as on the first try.
if not exist W:\elish\olddumps mkdir W:\elish\olddumps
move /y W:\Windows\Minidump\*.dmp W:\elish\olddumps\
if exist W:\Windows\MEMORY.DMP move /y W:\Windows\MEMORY.DMP W:\elish\olddumps\
dir W:\elish\olddumps
dir W:\Windows\Minidump
dir /a W:\pagefile.sys
reg load HKLM\ESYS W:\Windows\System32\config\SYSTEM
reg query "HKLM\ESYS\ControlSet001\Control\CrashControl"
reg query "HKLM\ESYS\ControlSet001\Control\Session Manager\Memory Management" /v PagingFiles
reg add "HKLM\ESYS\ControlSet001\Control\CrashControl" /v CrashDumpEnabled /t REG_DWORD /d 3 /f
reg add "HKLM\ESYS\ControlSet001\Control\CrashControl" /v MinidumpDir /t REG_EXPAND_SZ /d "%%SystemRoot%%\Minidump" /f
reg add "HKLM\ESYS\ControlSet001\Control\CrashControl" /v AutoReboot /t REG_DWORD /d 1 /f
reg query HKLM\ESYS\ControlSet001\Services\qcsmmu
reg delete HKLM\ESYS\ControlSet001\Services\qcsmmu /f
reg query "HKLM\ESYS\ControlSet001\Enum\ACPI\VEN_QCOM&DEV_2509&SUBSYS_MTP08250&REV_0002" /s
reg query "HKLM\ESYS\ControlSet001\Control\CrashControl"
reg unload HKLM\ESYS
dir W:\Windows\System32\DriverStore\FileRepository | find /i "qcsmmu"
rem Flush the volumes before the user cuts power (file system caches).
fsutil volume dismount W:
fsutil volume dismount S:
echo step done > con
