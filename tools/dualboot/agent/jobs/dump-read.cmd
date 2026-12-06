rem Read-only: bugcheck code/parameters of the kernel minidumps on W:, and the
rem BugCheck events (1001) Windows logged when it saved them.
for %%D in (W:\Windows\Minidump\*.dmp) do X:\elish\acpiname.exe -dump %%D
wevtutil qe "W:\Windows\System32\winevt\Logs\System.evtx" /lf:true /rd:true /c:4 /f:text /q:"*[System[(EventID=1001)]]"
rem Flush the esp before the user cuts power (FAT cache).
fsutil volume dismount S:
echo step done > con
