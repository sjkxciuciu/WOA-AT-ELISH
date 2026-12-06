rem Second breadcrumb round: PEP v0.12 (no SMMU probe, logs the crumb page every 2 s) and
rem the crumb qcsmmu that also fills that page.  The old crumb package is deleted first
rem (rmsmmu.ps1 from smmu-remove.cmd), then the new one is added, both by the one-shot
rem elishfix service; boot gpuv21 for this.  The Start=4 stub service goes now.
set F=W:\Windows\System32\DriverStore\FileRepository\qcpep.wd8250.inf_arm64_5946bbfc6d49db89
if not exist %F%\qcpep8250.sys (echo driver store path missing & goto :end)
if not exist X:\elish\smmuc\qcsmmu8250.inf (echo no smmuc files & goto :end)
if not exist W:\elish\rmsmmu.ps1 (echo no rmsmmu.ps1 & goto :end)
copy /y X:\elish\pepc\qcpep8250.sys %F%\qcpep8250.sys
dir %F%\qcpep8250.sys
if exist W:\elish\smmuc rmdir /s /q W:\elish\smmuc
mkdir W:\elish\smmuc
copy /y X:\elish\smmuc\* W:\elish\smmuc\
dir W:\elish\smmuc
> W:\elish\fix.cmd echo sc delete elishfix
>> W:\elish\fix.cmd echo ping -n 90 127.0.0.1
>> W:\elish\fix.cmd echo powershell -NoProfile -ExecutionPolicy Bypass -File C:\elish\rmsmmu.ps1
>> W:\elish\fix.cmd echo powershell -NoProfile -Command "Set-Date -Date '2026-11-05 12:00'"
>> W:\elish\fix.cmd echo certutil -addstore -f Root C:\elish\smmuc\elish-test.cer
>> W:\elish\fix.cmd echo certutil -addstore -f TrustedPublisher C:\elish\smmuc\elish-test.cer
>> W:\elish\fix.cmd echo pnputil /add-driver C:\elish\smmuc\qcsmmu8250.inf
>> W:\elish\fix.cmd echo pnputil /enum-drivers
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
reg unload HKLM\ESYS
echo smmu crumb2 staged
:end
fsutil volume dismount W:
fsutil volume dismount S:
echo step done > con
