rem Read-only: BthMini/BTHPORT services and the whole setupapi.dev.log
rem (WinPE has no findstr; the PC filters it).
echo step 1 services > con
reg load HKLM\ESYS W:\Windows\System32\config\SYSTEM
reg query "HKLM\ESYS\ControlSet001\Services\BthMini"
reg query "HKLM\ESYS\ControlSet001\Services\BTHPORT"
reg query "HKLM\ESYS\ControlSet001\Services\BTHUSB" /v Start
reg query "HKLM\ESYS\ControlSet001\Services\bthserv" /v Start
reg unload HKLM\ESYS
echo step 2 setupapi.dev.log > con
dir W:\Windows\INF\setupapi*.log
echo ==== setupapi.dev.log ====
type W:\Windows\INF\setupapi.dev.log
echo step 3 done > con
