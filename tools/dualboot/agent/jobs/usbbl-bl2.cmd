rem Replace elishbl.sys with the fixed one (named device object, code 31 before).
copy /y X:\elish\bl\elishbl.sys W:\Windows\System32\drivers\elishbl.sys
dir W:\Windows\System32\drivers\elishbl.sys
echo usbbl-bl2 done
rem Flush the volumes before the user cuts power (file system caches).
fsutil volume dismount W:
fsutil volume dismount S:
echo step done > con
