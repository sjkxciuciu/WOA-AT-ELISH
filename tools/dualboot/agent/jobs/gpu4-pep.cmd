rem GPU stage 1 again on the 10-30 reinstall: boot on cores 0-6 with UEFI gpuv3
rem (PEP0 in the DSDT), keep a dump of any bugcheck, install qcpep from the
rem one-shot service.  Also takes the USB probe off the desktop.
del W:\Users\Public\Desktop\UsbProbe.exe
bcdedit /store S:\EFI\Microsoft\Boot\BCD /set {default} numproc 7
bcdedit /store S:\EFI\Microsoft\Boot\BCD /enum {default}
mkdir W:\elish\kona\pep 2>nul
copy /y X:\elish\kona\pep\* W:\elish\kona\pep\ >nul
> W:\elish\fix.cmd echo sc delete elishfix
>> W:\elish\fix.cmd echo ping -n 60 127.0.0.1
rem No RTC: Windows sits at 2022-05 and rejects the 2026 test certificate.
>> W:\elish\fix.cmd echo powershell -NoProfile -Command "Set-Date -Date '2026-10-31 12:00'"
>> W:\elish\fix.cmd echo certutil -addstore -f Root C:\elish\kona\pep\elish-test.cer
>> W:\elish\fix.cmd echo certutil -addstore -f TrustedPublisher C:\elish\kona\pep\elish-test.cer
>> W:\elish\fix.cmd echo ping -n 20 127.0.0.1
>> W:\elish\fix.cmd echo pnputil /add-driver C:\elish\kona\pep\qcpep.wd8250.inf /install
>> W:\elish\fix.cmd echo sc query qcpep
> W:\elish\fixrun.cmd echo call C:\elish\fix.cmd ^> C:\elish\fix.log 2^>^&1
reg load HKLM\ESYS W:\Windows\System32\config\SYSTEM
set S=HKLM\ESYS\ControlSet001
reg add %S%\Control\CrashControl /v AutoReboot /t REG_DWORD /d 0 /f
reg add %S%\Control\CrashControl /v CrashDumpEnabled /t REG_DWORD /d 3 /f
set K=%S%\Services\elishfix
reg add %K% /v Type /t REG_DWORD /d 16 /f
reg add %K% /v Start /t REG_DWORD /d 2 /f
reg add %K% /v ErrorControl /t REG_DWORD /d 0 /f
reg add %K% /v ImagePath /t REG_EXPAND_SZ /d "%%SystemRoot%%\System32\cmd.exe /c start /min C:\elish\fixrun.cmd" /f
reg add %K% /v ObjectName /t REG_SZ /d LocalSystem /f
reg unload HKLM\ESYS
echo gpu4-pep staged
rem Flush the volumes before the user cuts power (file system caches).
fsutil volume dismount W:
fsutil volume dismount S:
echo step done > con
