rem usbv1 hangs at the spinner.  Bisect: keep the USB0 changes, turn elishbl off
rem (Start 4).  Boots = the backlight driver hangs, still hangs = USB side.
reg load HKLM\ESYS W:\Windows\System32\config\SYSTEM
reg add "HKLM\ESYS\ControlSet001\Services\elishbl" /v Start /t REG_DWORD /d 4 /f
reg query "HKLM\ESYS\ControlSet001\Services\elishbl" /v Start
reg unload HKLM\ESYS
echo usbbl-nobl done
rem Flush the esp before the user cuts power (FAT cache).
fsutil volume dismount S:
echo step done > con
