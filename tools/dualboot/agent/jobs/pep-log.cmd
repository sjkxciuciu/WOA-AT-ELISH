rem Copy the log of work\sm8250-pep to S:\elish\peplog.txt for "getvar
rem pick:peplog.txt" + get_staged, and show it in the job result.
dir W:\Windows\elish-pep.log
copy /y /b W:\Windows\elish-pep.log S:\elish\peplog.txt
type W:\Windows\elish-pep.log
rem Flush the esp before the user cuts power (FAT cache).
fsutil volume dismount S:
echo step done > con
