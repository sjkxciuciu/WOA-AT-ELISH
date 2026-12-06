rem Put the breadcrumb qcsmmu (work\kona-signed\smmu-crumb) into the driver store, the
rem way smmu-install.cmd did: pnputil from the one-shot elishfix service.  Boot gpuv21
rem for this (MMU1 hidden), so the driver is stored but not started; gpuv20 then starts
rem it and the bars show how far it gets.  Undo: jobs\smmu-off.cmd.  PEP untouched.
if not exist X:\elish\smmuc\qcsmmu8250.inf (echo no smmuc files & goto :end)
if exist W:\elish\smmuc rmdir /s /q W:\elish\smmuc
mkdir W:\elish\smmuc
copy /y X:\elish\smmuc\* W:\elish\smmuc\
dir W:\elish\smmuc
> W:\elish\fix.cmd echo sc delete elishfix
>> W:\elish\fix.cmd echo ping -n 90 127.0.0.1
>> W:\elish\fix.cmd echo powershell -NoProfile -Command "Set-Date -Date '2026-11-04 12:00'"
>> W:\elish\fix.cmd echo certutil -addstore -f Root C:\elish\smmuc\elish-test.cer
>> W:\elish\fix.cmd echo certutil -addstore -f TrustedPublisher C:\elish\smmuc\elish-test.cer
>> W:\elish\fix.cmd echo pnputil /add-driver C:\elish\smmuc\qcsmmu8250.inf
>> W:\elish\fix.cmd echo pnputil /enum-drivers
>> W:\elish\fix.cmd echo sc query qcsmmu
type W:\elish\fix.cmd
> W:\elish\fixrun.cmd echo call C:\elish\fix.cmd ^> C:\elish\fix.log 2^>^&1
if exist W:\elish\fix.log del W:\elish\fix.log
reg load HKLM\ESYS W:\Windows\System32\config\SYSTEM
set K=HKLM\ESYS\ControlSet001\Services\elishfix
reg add %K% /v Type /t REG_DWORD /d 16 /f
reg add %K% /v Start /t REG_DWORD /d 2 /f
reg add %K% /v ErrorControl /t REG_DWORD /d 0 /f
reg add %K% /v ImagePath /t REG_EXPAND_SZ /d "%%SystemRoot%%\System32\cmd.exe /c start /min C:\elish\fixrun.cmd" /f
reg add %K% /v ObjectName /t REG_SZ /d LocalSystem /f
reg unload HKLM\ESYS
echo smmu crumb staged
:end
fsutil volume dismount W:
fsutil volume dismount S:
echo step done > con
