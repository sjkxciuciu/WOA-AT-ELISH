rem W1: stage the render-only WDDM driver (elishgpu) for the Adreno 650.  The PEP stays as
rem it is (v0.41 or newer, already in the driver store; refreshed here from the PE image).
rem A one-shot service (elishfix) adds the test certificate and runs pnputil /install on the
rem next Windows boot, then records the device state in C:\elish\fix.log.
rem Undo: jobs\w1-off.cmd (elishgpu Start=4).
set F=W:\Windows\System32\DriverStore\FileRepository\qcpep.wd8250.inf_arm64_5946bbfc6d49db89
if not exist %F%\qcpep8250.sys (echo driver store path missing & goto :end)
if not exist X:\elish\gpukmd\elishgpu.inf (echo no gpukmd package in the PE image & goto :end)
copy /y X:\elish\pepc\qcpep8250.sys %F%\qcpep8250.sys
dir %F%\qcpep8250.sys
copy /y X:\elish\pepc\a650_gmu.bin W:\Windows\elish-a650-gmu.bin
copy /y X:\elish\pepc\a650_sqe.fw W:\Windows\elish-a650-sqe.fw
copy /y X:\elish\pepc\a650_zap.elf W:\Windows\elish-a650-zap.elf
if not exist W:\elish mkdir W:\elish
if not exist W:\elish\gpukmd mkdir W:\elish\gpukmd
copy /y X:\elish\gpukmd\* W:\elish\gpukmd\
dir W:\elish\gpukmd
> W:\elish\fix.cmd echo sc delete elishfix
>> W:\elish\fix.cmd echo ping -n 60 127.0.0.1
>> W:\elish\fix.cmd echo powershell -NoProfile -Command "if ((Get-Date) -lt [datetime]'2026-11-14') { Set-Date -Date '2026-11-14 12:00' }"
>> W:\elish\fix.cmd echo certutil -addstore -f Root C:\elish\gpukmd\elish-test.cer
>> W:\elish\fix.cmd echo certutil -addstore -f TrustedPublisher C:\elish\gpukmd\elish-test.cer
>> W:\elish\fix.cmd echo echo ==== devices before
>> W:\elish\fix.cmd echo pnputil /enum-devices /deviceid "ACPI\QCOM253A"
>> W:\elish\fix.cmd echo pnputil /enum-devices /deviceid "ACPI\VEN_QCOM&DEV_253A"
>> W:\elish\fix.cmd echo echo ==== install
>> W:\elish\fix.cmd echo pnputil /add-driver C:\elish\gpukmd\elishgpu.inf /install
>> W:\elish\fix.cmd echo ping -n 30 127.0.0.1
>> W:\elish\fix.cmd echo echo ==== devices after
>> W:\elish\fix.cmd echo pnputil /enum-devices /class Display /drivers
>> W:\elish\fix.cmd echo pnputil /enum-devices /problem
>> W:\elish\fix.cmd echo sc query elishgpu
>> W:\elish\fix.cmd echo type C:\Windows\elish-gpu-kmd.log
>> W:\elish\fix.cmd echo echo ==== fix done
type W:\elish\fix.cmd
> W:\elish\fixrun.cmd echo call C:\elish\fix.cmd ^> C:\elish\fix.log 2^>^&1
if exist W:\elish\fix.log del W:\elish\fix.log
reg load HKLM\ESYS W:\Windows\System32\config\SYSTEM
reg add HKLM\ESYS\ControlSet001\Services\qcpep /v Start /t REG_DWORD /d 0 /f
set K=HKLM\ESYS\ControlSet001\Services\elishfix
reg add %K% /v Type /t REG_DWORD /d 16 /f
reg add %K% /v Start /t REG_DWORD /d 2 /f
reg add %K% /v ErrorControl /t REG_DWORD /d 0 /f
reg add %K% /v ImagePath /t REG_EXPAND_SZ /d "%%SystemRoot%%\System32\cmd.exe /c start /min C:\elish\fixrun.cmd" /f
reg add %K% /v ObjectName /t REG_SZ /d LocalSystem /f
reg unload HKLM\ESYS
echo w1 install staged
:end
fsutil volume dismount W:
fsutil volume dismount S:
echo step done > con
