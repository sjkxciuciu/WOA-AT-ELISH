rem Fetch the log of the install and of the PEP.
type W:\elish\fix.log
copy /y /b W:\Windows\elish-pep.log S:\elish\peplog.txt
fsutil volume dismount S:
echo step done > con
