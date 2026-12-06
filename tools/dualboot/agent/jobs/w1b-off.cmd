rem W1b undo: keep both elish GPU services from starting and cancel a pending one-shot.
rem Nothing is deleted.  GPU0 keeps whatever driver it has (display.inf after W1b's fix).
reg load HKLM\ESYS W:\Windows\System32\config\SYSTEM
reg add HKLM\ESYS\ControlSet001\Services\elishrgpu /v Start /t REG_DWORD /d 4 /f
reg add HKLM\ESYS\ControlSet001\Services\elishgpu /v Start /t REG_DWORD /d 4 /f
reg add HKLM\ESYS\ControlSet001\Services\elishfix /v Start /t REG_DWORD /d 4 /f
reg query HKLM\ESYS\ControlSet001\Services\elishrgpu /v Start
reg unload HKLM\ESYS
echo w1b off
fsutil volume dismount W:
echo step done > con
