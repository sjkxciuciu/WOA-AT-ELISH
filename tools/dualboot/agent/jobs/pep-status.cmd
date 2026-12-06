rem One-shot status of this boot, written and flushed from inside Windows: is
rem qcpep running, and what do the PEP devices report?  Installs nothing.
> W:\elish\fix.cmd echo sc delete elishfix
>> W:\elish\fix.cmd echo ping -n 90 127.0.0.1
>> W:\elish\fix.cmd echo sc query qcpep
>> W:\elish\fix.cmd echo sc query qcscm
>> W:\elish\fix.cmd echo sc query qcspmi
>> W:\elish\fix.cmd echo sc query qcgpio
>> W:\elish\fix.cmd echo sc query nt36xxx
>> W:\elish\fix.cmd echo pnputil /enum-devices /instanceid "ACPI\QCOM2519\2&daba3ff&0"
>> W:\elish\fix.cmd echo pnputil /enum-devices /instanceid "ACPI\QCOM250D\0"
>> W:\elish\fix.cmd echo driverquery /fo table
>> W:\elish\fix.cmd echo wevtutil epl System C:\elish\system-now.evtx /ow:true
>> W:\elish\fix.cmd echo wevtutil qe System /rd:true /c:30 /f:text /q:"*[System[(Level=1 or Level=2)]]"
>> W:\elish\fix.cmd echo echo status done
> W:\elish\fixrun.cmd echo call C:\elish\fix.cmd ^> C:\elish\fix.log 2^>^&1
reg load HKLM\ESYS W:\Windows\System32\config\SYSTEM
set K=HKLM\ESYS\ControlSet001\Services\elishfix
reg add %K% /v Type /t REG_DWORD /d 16 /f
reg add %K% /v Start /t REG_DWORD /d 2 /f
reg add %K% /v ErrorControl /t REG_DWORD /d 0 /f
reg add %K% /v ImagePath /t REG_EXPAND_SZ /d "%%SystemRoot%%\System32\cmd.exe /c start /min C:\elish\fixrun.cmd" /f
reg add %K% /v ObjectName /t REG_SZ /d LocalSystem /f
reg unload HKLM\ESYS
echo pep-status staged
rem Flush the volumes before the user cuts power (file system caches).
fsutil volume dismount W:
fsutil volume dismount S:
echo step done > con
