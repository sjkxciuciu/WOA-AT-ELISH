rem Separation test, part 1: take the qcsmmu package out of the driver store, so that a
rem gpuv20 boot (MMU1 visible) finds no driver for it.  Done online by pnputil from the
rem one-shot elishfix service, as smmu-install.cmd added it; boot gpuv21 (MMU1 hidden) for
rem this.  The Start=4 stub service goes now.  Result: jobs\smmu-log.cmd (fix.log).
mkdir W:\elish 2>nul
> W:\elish\rmsmmu.ps1 echo $o = pnputil /enum-drivers ^| Out-String
>> W:\elish\rmsmmu.ps1 echo $o
>> W:\elish\rmsmmu.ps1 echo $m = [regex]::Matches($o, '(oem\d+\.inf)[^^\n]*\n[^^\n]*qcsmmu8250\.inf')
>> W:\elish\rmsmmu.ps1 echo "matches: " + $m.Count
>> W:\elish\rmsmmu.ps1 echo foreach ($x in $m) { pnputil /delete-driver $x.Groups[1].Value /uninstall /force }
>> W:\elish\rmsmmu.ps1 echo Get-ChildItem C:\Windows\System32\DriverStore\FileRepository -Filter 'qcsmmu*'
>> W:\elish\rmsmmu.ps1 echo "remove done"
type W:\elish\rmsmmu.ps1
> W:\elish\fix.cmd echo sc delete elishfix
>> W:\elish\fix.cmd echo ping -n 90 127.0.0.1
>> W:\elish\fix.cmd echo powershell -NoProfile -ExecutionPolicy Bypass -File C:\elish\rmsmmu.ps1
>> W:\elish\fix.cmd echo sc query qcsmmu
type W:\elish\fix.cmd
> W:\elish\fixrun.cmd echo call C:\elish\fix.cmd ^> C:\elish\fix.log 2^>^&1
if exist W:\elish\fix.log del W:\elish\fix.log
reg load HKLM\ESYS W:\Windows\System32\config\SYSTEM
reg delete HKLM\ESYS\ControlSet001\Services\qcsmmu /f
set K=HKLM\ESYS\ControlSet001\Services\elishfix
reg add %K% /v Type /t REG_DWORD /d 16 /f
reg add %K% /v Start /t REG_DWORD /d 2 /f
reg add %K% /v ErrorControl /t REG_DWORD /d 0 /f
reg add %K% /v ImagePath /t REG_EXPAND_SZ /d "%%SystemRoot%%\System32\cmd.exe /c start /min C:\elish\fixrun.cmd" /f
reg add %K% /v ObjectName /t REG_SZ /d LocalSystem /f
reg query %K%
reg unload HKLM\ESYS
dir W:\Windows\System32\DriverStore\FileRepository | find /i "qcsmmu"
echo smmu remove staged
fsutil volume dismount W:
fsutil volume dismount S:
echo step done > con
