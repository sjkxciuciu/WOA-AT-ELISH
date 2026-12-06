rem Rollback for smmu-install.cmd: keep qcsmmu from starting.
reg load HKLM\ESYS W:\Windows\System32\config\SYSTEM
reg add HKLM\ESYS\ControlSet001\Services\qcsmmu /v Start /t REG_DWORD /d 4 /f
reg add HKLM\ESYS\ControlSet001\Services\elishfix /v Start /t REG_DWORD /d 4 /f
reg query HKLM\ESYS\ControlSet001\Services\qcsmmu /v Start
reg unload HKLM\ESYS
fsutil volume dismount W:
fsutil volume dismount S:
echo step done > con
