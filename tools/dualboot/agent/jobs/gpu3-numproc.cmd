rem gpuv3: the CLOCK_WATCHDOG_TIMEOUTs were core 7 (prime) not answering IPIs,
rem with qcpep not even installed.  Boot Windows on cores 0-6 (numproc 7),
rem processor idle back on, then install and start qcpep from the one-shot
rem service as before.
bcdedit /store S:\EFI\Microsoft\Boot\BCD /set {default} numproc 7
bcdedit /store S:\EFI\Microsoft\Boot\BCD /enum {default}
mkdir W:\elish\kona\pep 2>nul
copy /y X:\elish\kona\pep\* W:\elish\kona\pep\ >nul
> W:\elish\fix.cmd echo sc delete elishfix
>> W:\elish\fix.cmd echo ping -n 60 127.0.0.1
>> W:\elish\fix.cmd echo powercfg /setacvalueindex scheme_current sub_processor IDLEDISABLE 0
>> W:\elish\fix.cmd echo powercfg /setdcvalueindex scheme_current sub_processor IDLEDISABLE 0
>> W:\elish\fix.cmd echo powercfg /setactive scheme_current
>> W:\elish\fix.cmd echo certutil -addstore -f Root C:\elish\kona\pep\elish-test.cer
>> W:\elish\fix.cmd echo certutil -addstore -f TrustedPublisher C:\elish\kona\pep\elish-test.cer
>> W:\elish\fix.cmd echo ping -n 20 127.0.0.1
>> W:\elish\fix.cmd echo pnputil /add-driver C:\elish\kona\pep\qcpep.wd8250.inf /install
>> W:\elish\fix.cmd echo sc query qcpep
> W:\elish\fixrun.cmd echo call C:\elish\fix.cmd ^> C:\elish\fix.log 2^>^&1
reg load HKLM\ESYS W:\Windows\System32\config\SYSTEM
set K=HKLM\ESYS\ControlSet001\Services\elishfix
reg add %K% /v Type /t REG_DWORD /d 16 /f
reg add %K% /v Start /t REG_DWORD /d 2 /f
reg add %K% /v ErrorControl /t REG_DWORD /d 0 /f
reg add %K% /v ImagePath /t REG_EXPAND_SZ /d "%%SystemRoot%%\System32\cmd.exe /c start /min C:\elish\fixrun.cmd" /f
reg add %K% /v ObjectName /t REG_SZ /d LocalSystem /f
reg unload HKLM\ESYS
echo gpu3-numproc staged
rem Flush the esp before the user cuts power (FAT cache).
fsutil volume dismount S:
echo step done > con
