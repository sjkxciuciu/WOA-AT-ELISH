rem After the gpuv20 retest: show any new dump and copy the newest to S:\elish\crash.dmp
rem ("getvar pick:crash.dmp"), save what the hive says about qcsmmu, copy the PEP log, then
rem keep qcsmmu from starting again.
dir /o-d W:\Windows\Minidump
dir W:\Windows\MEMORY.DMP
for %%D in (W:\Windows\Minidump\*.dmp) do X:\elish\acpiname.exe -dump %%D
set NEWEST=
for /f "delims=" %%D in ('dir /b /o-d W:\Windows\Minidump\*.dmp') do if not defined NEWEST set NEWEST=%%D
echo newest: %NEWEST%
if defined NEWEST copy /y /b W:\Windows\Minidump\%NEWEST% S:\elish\crash.dmp
reg load HKLM\ESYS W:\Windows\System32\config\SYSTEM
reg query HKLM\ESYS\ControlSet001\Services\qcsmmu
reg query "HKLM\ESYS\ControlSet001\Enum\ACPI\VEN_QCOM&DEV_2509&SUBSYS_MTP08250&REV_0002" /s
rem Only when the service exists: a bare Start value would leave a stub service key.
reg query HKLM\ESYS\ControlSet001\Services\qcsmmu /v ImagePath >nul 2>&1 && reg add HKLM\ESYS\ControlSet001\Services\qcsmmu /v Start /t REG_DWORD /d 4 /f
reg unload HKLM\ESYS
dir W:\Windows\elish-pep.log
copy /y /b W:\Windows\elish-pep.log S:\elish\peplog.txt
type W:\Windows\elish-pep.log
dir S:\elish
rem Flush the volumes before the user cuts power (file system caches).
fsutil volume dismount W:
fsutil volume dismount S:
echo step done > con
