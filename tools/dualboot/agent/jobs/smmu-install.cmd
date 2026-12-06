rem Install qcsmmu (GPU SMMU only: gpuv19 hides MMU0) the way gpu1-test.cmd installed
rem qcpep: pnputil from a one-shot service, because the catalog is test-signed.
rem Undo: jobs\smmu-off.cmd.  The clock is set first: this Windows runs at 2022 (no RTC) and
rem pnputil rejected the catalog because the elish-test cert starts in 2026.
set F=W:\Windows\System32\DriverStore\FileRepository\qcpep.wd8250.inf_arm64_5946bbfc6d49db89
if not exist %F%\qcpep8250.sys (echo driver store path missing & goto :end)
copy /y X:\elish\pepc\qcpep8250.sys %F%\qcpep8250.sys
dir %F%\qcpep8250.sys
if not exist W:\elish\smmu\qcsmmu8250.inf if not exist X:\elish\smmu\qcsmmu8250.inf (echo no smmu files & goto :end)
mkdir W:\elish\smmu 2>nul
if exist X:\elish\smmu\qcsmmu8250.inf copy /y X:\elish\smmu\* W:\elish\smmu\
> W:\elish\fix.cmd echo sc delete elishfix
>> W:\elish\fix.cmd echo ping -n 90 127.0.0.1
>> W:\elish\fix.cmd echo powershell -NoProfile -Command "Set-Date -Date '2026-11-03 12:00'"
>> W:\elish\fix.cmd echo certutil -addstore -f Root C:\elish\smmu\elish-test.cer
>> W:\elish\fix.cmd echo certutil -addstore -f TrustedPublisher C:\elish\smmu\elish-test.cer
>> W:\elish\fix.cmd echo pnputil /add-driver C:\elish\smmu\qcsmmu8250.inf /install
>> W:\elish\fix.cmd echo sc query qcsmmu
>> W:\elish\fix.cmd echo pnputil /enum-devices /problem
type W:\elish\fix.cmd
> W:\elish\fixrun.cmd echo call C:\elish\fix.cmd ^> C:\elish\fix.log 2^>^&1
reg load HKLM\ESYS W:\Windows\System32\config\SYSTEM
set K=HKLM\ESYS\ControlSet001\Services\elishfix
reg add %K% /v Type /t REG_DWORD /d 16 /f
reg add %K% /v Start /t REG_DWORD /d 2 /f
reg add %K% /v ErrorControl /t REG_DWORD /d 0 /f
reg add %K% /v ImagePath /t REG_EXPAND_SZ /d "%%SystemRoot%%\System32\cmd.exe /c start /min C:\elish\fixrun.cmd" /f
reg add %K% /v ObjectName /t REG_SZ /d LocalSystem /f
reg unload HKLM\ESYS
echo smmu staged
:end
fsutil volume dismount W:
fsutil volume dismount S:
echo step done > con
