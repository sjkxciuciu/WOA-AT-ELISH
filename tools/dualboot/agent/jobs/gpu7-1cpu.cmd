rem Decisive PEP test, not run yet.  CLOCK_WATCHDOG_TIMEOUT needs a second
rem processor that does not answer: with numproc 1 it cannot happen, so this
rem shows what qcpep does next.  A hang here is a different problem from the IPI.
bcdedit /store S:\EFI\Microsoft\Boot\BCD /set {default} numproc 1
bcdedit /store S:\EFI\Microsoft\Boot\BCD /enum {default}
reg load HKLM\ESYS W:\Windows\System32\config\SYSTEM
rem Only look: whether qcpep got installed before the blue screen is still unknown.
rem If it is missing or Start is 4, fix that first (pnputil needs the clock set).
reg query HKLM\ESYS\ControlSet001\Services\qcpep
reg unload HKLM\ESYS
echo gpu7-1cpu staged
rem Flush the volumes before the user cuts power (file system caches).
fsutil volume dismount W:
fsutil volume dismount S:
echo step done > con
