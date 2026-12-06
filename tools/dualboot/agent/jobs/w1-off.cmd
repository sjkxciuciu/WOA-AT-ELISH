rem W1 undo: keep the elishgpu driver from starting (Start=4) and cancel a pending one-shot
rem install, e.g. after a boot-time bluescreen.  Nothing is deleted.
reg load HKLM\ESYS W:\Windows\System32\config\SYSTEM
reg add HKLM\ESYS\ControlSet001\Services\elishgpu /v Start /t REG_DWORD /d 4 /f
reg query HKLM\ESYS\ControlSet001\Services\elishgpu
reg add HKLM\ESYS\ControlSet001\Services\elishfix /v Start /t REG_DWORD /d 4 /f
reg unload HKLM\ESYS
echo w1 off
fsutil volume dismount W:
echo step done > con
