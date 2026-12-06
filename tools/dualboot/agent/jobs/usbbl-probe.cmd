rem elishbl.sys with the xHCI step ioctl, and usbprobe.exe on the public desktop.
copy /y X:\elish\bl\elishbl.sys W:\Windows\System32\drivers\elishbl.sys
copy /y X:\elish\bl\usbprobe.exe W:\Users\Public\Desktop\UsbProbe.exe
dir W:\Users\Public\Desktop\UsbProbe.exe W:\Windows\System32\drivers\elishbl.sys
echo usbbl-probe done
rem Flush the volumes before the user cuts power (file system caches).
fsutil volume dismount W:
fsutil volume dismount S:
echo step done > con
