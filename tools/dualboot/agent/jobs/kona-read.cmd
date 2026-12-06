rem Read-only after a kona-layer boot: the install log, driver services, newest
rem dump headers and the newest minidump for "getvar pick:crash.dmp".
type W:\elish\fix.log
reg load HKLM\ESYS W:\Windows\System32\config\SYSTEM
for %%S in (qcscm QcTrEE qcsmmu qcspmi qcgpio qcpep) do reg query "HKLM\ESYS\ControlSet001\Services\%%S" /v Start
reg unload HKLM\ESYS
wevtutil qe "W:\Windows\System32\winevt\Logs\Microsoft-Windows-Kernel-PnP%%4Configuration.evtx" /lf:true /rd:true /c:10 /f:text /q:"*[System[(EventID=411)]]"
wevtutil qe "W:\Windows\System32\winevt\Logs\System.evtx" /lf:true /rd:true /c:6 /f:text /q:"*[System[(EventID=1001 or EventID=7026 or EventID=219)]]"
dir W:\Windows\Minidump
for %%D in (W:\Windows\Minidump\*.dmp) do X:\elish\acpiname.exe -dump %%D
set NEWEST=
for /f "delims=" %%D in ('dir /b /o-d W:\Windows\Minidump\*.dmp') do if not defined NEWEST set NEWEST=%%D
if defined NEWEST copy /y /b W:\Windows\Minidump\%NEWEST% S:\elish\crash.dmp
rem Flush the esp before the user cuts power (FAT cache).
fsutil volume dismount S:
echo step done > con
