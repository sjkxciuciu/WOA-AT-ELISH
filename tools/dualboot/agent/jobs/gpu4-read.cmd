rem Read-only: the PEP install result (pep-read.cmd) and the newest minidump
rem copied to S:\elish\crash.dmp for "getvar pick:crash.dmp" + get_staged.
type W:\elish\fix.log
reg load HKLM\ESYS W:\Windows\System32\config\SYSTEM
reg query "HKLM\ESYS\ControlSet001\Enum\ACPI\QCOM2519" /s
reg query "HKLM\ESYS\ControlSet001\Services\qcpep"
reg unload HKLM\ESYS
wevtutil qe "W:\Windows\System32\winevt\Logs\Microsoft-Windows-Kernel-PnP%%4Configuration.evtx" /lf:true /rd:true /c:6 /f:text /q:"*[System[(EventID=411 or EventID=400)]]"
wevtutil qe "W:\Windows\System32\winevt\Logs\System.evtx" /lf:true /rd:true /c:8 /f:text /q:"*[System[(Level=1 or Level=2)]]"
dir W:\Windows\Minidump W:\Windows\MEMORY.DMP
for %%D in (W:\Windows\Minidump\*.dmp) do X:\elish\acpiname.exe -dump %%D
set NEWEST=
for /f "delims=" %%D in ('dir /b /o-d W:\Windows\Minidump\*.dmp') do if not defined NEWEST set NEWEST=%%D
if defined NEWEST copy /y /b W:\Windows\Minidump\%NEWEST% S:\elish\crash.dmp
rem Flush the esp before the user cuts power (FAT cache).
fsutil volume dismount S:
echo step done > con
