rem PEP with the full DSDT (gpuv9, _LPI hidden) on top of qcscm, qcspmi, qcgpio.
rem pep-off.cmd turns it off again.  numproc 7 and AutoReboot=0 stay as they are.
> W:\elish\fix.cmd echo sc delete elishfix
>> W:\elish\fix.cmd echo ping -n 60 127.0.0.1
>> W:\elish\fix.cmd echo powershell -NoProfile -Command "Set-Date -Date '2026-10-31 12:00'"
>> W:\elish\fix.cmd echo sc config qcpep start= boot
>> W:\elish\fix.cmd echo pnputil /add-driver C:\elish\kona\pep\qcpep.wd8250.inf /install
>> W:\elish\fix.cmd echo sc query qcpep
>> W:\elish\fix.cmd echo ping -n 60 127.0.0.1
>> W:\elish\fix.cmd echo pnputil /enum-devices /instanceid "ACPI\QCOM2519\0"
>> W:\elish\fix.cmd echo pnputil /enum-devices /problem
> W:\elish\fixrun.cmd echo call C:\elish\fix.cmd ^> C:\elish\fix.log 2^>^&1
reg load HKLM\ESYS W:\Windows\System32\config\SYSTEM
set K=HKLM\ESYS\ControlSet001\Services\elishfix
reg add %K% /v Type /t REG_DWORD /d 16 /f
reg add %K% /v Start /t REG_DWORD /d 2 /f
reg add %K% /v ErrorControl /t REG_DWORD /d 0 /f
reg add %K% /v ImagePath /t REG_EXPAND_SZ /d "%%SystemRoot%%\System32\cmd.exe /c start /min C:\elish\fixrun.cmd" /f
reg add %K% /v ObjectName /t REG_SZ /d LocalSystem /f
reg add HKLM\ESYS\ControlSet001\Services\qcpep /v Start /t REG_DWORD /d 0 /f
reg query HKLM\ESYS\ControlSet001\Services\qcpep
reg unload HKLM\ESYS
echo pep-on staged
rem Flush the volumes before the user cuts power (file system caches).
fsutil volume dismount W:
fsutil volume dismount S:
echo step done > con
