rem Turn elishbl back on (Start 3) after usbbl-nobl.cmd.  Boot with usbv2a: the
rem usbv1 hang was the xHCI binding, not the backlight.
reg load HKLM\ESYS W:\Windows\System32\config\SYSTEM
reg add "HKLM\ESYS\ControlSet001\Services\elishbl" /v Start /t REG_DWORD /d 3 /f
reg query "HKLM\ESYS\ControlSet001\Services\elishbl" /v Start
reg unload HKLM\ESYS
echo usbbl-blon done
rem Flush the esp before the user cuts power (FAT cache).
fsutil volume dismount S:
echo step done > con
