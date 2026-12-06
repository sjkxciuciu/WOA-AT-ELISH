rem Read-only: the log of usbprobe.exe; the last "start" line without a "done"
rem line is the step that hung.
type W:\elish\usbprobe.log
X:\elish\acpiname.exe -table ELUS
rem Flush the esp before the user cuts power (FAT cache).
fsutil volume dismount S:
echo step done > con
