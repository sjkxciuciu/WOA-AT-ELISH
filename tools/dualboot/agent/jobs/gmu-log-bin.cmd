rem Copy elish-gmu.log byte for byte to S:\elish\gmulog.txt, for "getvar pick:gmulog.txt"
rem + get_staged.  type cannot be used: after a reset the file can hold zero bytes and
rem the job result is cut at the first one.
dir W:\Windows\elish-gmu.log W:\Windows\elish-pep.log
copy /y /b W:\Windows\elish-gmu.log S:\elish\gmulog.txt
copy /y /b W:\Windows\elish-pep.log S:\elish\peplog.txt
fsutil volume dismount S:
echo step done > con
