rem After a hang with qcsmmu: save what the hive and logs say, then keep qcsmmu from starting.
reg load HKLM\ESYS W:\Windows\System32\config\SYSTEM
reg query HKLM\ESYS\ControlSet001\Services\qcsmmu
reg query "HKLM\ESYS\ControlSet001\Enum\ACPI\VEN_QCOM&DEV_2509&SUBSYS_MTP08250&REV_0002" /s
reg query "HKLM\ESYS\ControlSet001\Enum\ACPI\VEN_QCOM&DEV_2509&SUBSYS_MTP08250&REV_FFFF" /s /v Driver
reg add HKLM\ESYS\ControlSet001\Services\qcsmmu /v Start /t REG_DWORD /d 4 /f
reg query HKLM\ESYS\ControlSet001\Services\qcsmmu /v Start
reg unload HKLM\ESYS
dir W:\Windows\elish-pep.log
copy /y /b W:\Windows\elish-pep.log S:\elish\peplog.txt
dir /o-d W:\Windows\Minidump
fsutil volume dismount W:
fsutil volume dismount S:
echo step done > con
