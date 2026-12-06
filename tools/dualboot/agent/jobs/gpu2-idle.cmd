rem gpuv2: qcpep now starts (SOSI fixed) but bugchecks CLOCK_WATCHDOG_TIMEOUT,
rem likely a core parked in an idle state it does not wake from.  Show the new
rem dumps, keep qcpep off for the boot, and let the one-shot service turn off
rem processor idle (powercfg IDLEDISABLE) before it starts qcpep again.
X:\elish\acpiname.exe SOSI SOID
for %%D in (W:\Windows\Minidump\*.dmp) do X:\elish\acpiname.exe -dump %%D
type W:\elish\fix.log
mkdir W:\elish\kona\pep 2>nul
copy /y X:\elish\kona\pep\* W:\elish\kona\pep\ >nul
> W:\elish\fix.cmd echo sc delete elishfix
>> W:\elish\fix.cmd echo ping -n 60 127.0.0.1
>> W:\elish\fix.cmd echo powercfg /setacvalueindex scheme_current sub_processor IDLEDISABLE 1
>> W:\elish\fix.cmd echo powercfg /setdcvalueindex scheme_current sub_processor IDLEDISABLE 1
>> W:\elish\fix.cmd echo powercfg /setactive scheme_current
>> W:\elish\fix.cmd echo powercfg /qh scheme_current sub_processor IDLEDISABLE
>> W:\elish\fix.cmd echo ping -n 20 127.0.0.1
>> W:\elish\fix.cmd echo certutil -addstore -f Root C:\elish\kona\pep\elish-test.cer
>> W:\elish\fix.cmd echo certutil -addstore -f TrustedPublisher C:\elish\kona\pep\elish-test.cer
>> W:\elish\fix.cmd echo sc config qcpep start= boot
>> W:\elish\fix.cmd echo pnputil /add-driver C:\elish\kona\pep\qcpep.wd8250.inf /install
>> W:\elish\fix.cmd echo pnputil /restart-device "ACPI\QCOM2519\2&daba3ff&0"
>> W:\elish\fix.cmd echo sc query qcpep
> W:\elish\fixrun.cmd echo call C:\elish\fix.cmd ^> C:\elish\fix.log 2^>^&1
type W:\elish\fix.cmd
reg load HKLM\ESYS W:\Windows\System32\config\SYSTEM
reg query "HKLM\ESYS\ControlSet001\Services\qcpep"
reg add "HKLM\ESYS\ControlSet001\Services\qcpep" /v Start /t REG_DWORD /d 4 /f
set K=HKLM\ESYS\ControlSet001\Services\elishfix
reg add %K% /v Type /t REG_DWORD /d 16 /f
reg add %K% /v Start /t REG_DWORD /d 2 /f
reg add %K% /v ErrorControl /t REG_DWORD /d 0 /f
reg add %K% /v ImagePath /t REG_EXPAND_SZ /d "%%SystemRoot%%\System32\cmd.exe /c start /min C:\elish\fixrun.cmd" /f
reg add %K% /v ObjectName /t REG_SZ /d LocalSystem /f
reg unload HKLM\ESYS
echo gpu2-idle staged
rem Flush the esp before the user cuts power (FAT cache).
fsutil volume dismount S:
echo step done > con
