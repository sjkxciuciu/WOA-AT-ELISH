rem W1b: the render-only WDDM driver on its own root device (ROOT\ELISHGPU, service elishrgpu),
rem like Microsoft's Basic Render Driver.  W1 put it on the ACPI GPU0 device itself: that
rem replaced the Basic Display Adapter (the screen) and the SoC reset within a second.
rem Offline here: the W1 service elishgpu is disabled (its oem7 package still matches GPU0).
rem One-shot elishfix on the next boot: GPU0 back to display.inf (devcon update, forced), then
rem devcon install of elishrgpu on ROOT\ELISHGPU, device state and logs into C:\elish\fix.log.
rem Undo: jobs\w1b-off.cmd.
if not exist X:\elish\gpukmd\elishrgpu.inf (echo no W1b package in the PE image & goto :end)
if not exist X:\elish\tools\devcon.exe (echo no devcon in the PE image & goto :end)
if not exist W:\elish mkdir W:\elish
if not exist W:\elish\gpukmd mkdir W:\elish\gpukmd
copy /y X:\elish\gpukmd\* W:\elish\gpukmd\
copy /y X:\elish\tools\devcon.exe W:\elish\devcon.exe
dir W:\elish\gpukmd W:\elish\devcon.exe
> W:\elish\fix.cmd echo sc delete elishfix
>> W:\elish\fix.cmd echo ping -n 45 127.0.0.1
>> W:\elish\fix.cmd echo powershell -NoProfile -Command "if ((Get-Date) -lt [datetime]'2026-11-14') { Set-Date -Date '2026-11-14 12:00' }"
>> W:\elish\fix.cmd echo certutil -addstore -f Root C:\elish\gpukmd\elish-test.cer
>> W:\elish\fix.cmd echo certutil -addstore -f TrustedPublisher C:\elish\gpukmd\elish-test.cer
>> W:\elish\fix.cmd echo echo ==== GPU0 before
>> W:\elish\fix.cmd echo pnputil /enum-devices /deviceid "ACPI\VEN_QCOM&DEV_253A" /drivers
>> W:\elish\fix.cmd echo echo ==== GPU0 back to the Basic Display Adapter
>> W:\elish\fix.cmd echo C:\elish\devcon.exe update C:\Windows\INF\display.inf "ACPI\CLS_0003&SUBCLS_0000"
>> W:\elish\fix.cmd echo ping -n 10 127.0.0.1
>> W:\elish\fix.cmd echo pnputil /enum-devices /deviceid "ACPI\VEN_QCOM&DEV_253A" /drivers
>> W:\elish\fix.cmd echo echo ==== render device
>> W:\elish\fix.cmd echo C:\elish\devcon.exe install C:\elish\gpukmd\elishrgpu.inf ROOT\ELISHGPU
>> W:\elish\fix.cmd echo ping -n 30 127.0.0.1
>> W:\elish\fix.cmd echo echo ==== devices after
>> W:\elish\fix.cmd echo pnputil /enum-devices /class Display /drivers
>> W:\elish\fix.cmd echo pnputil /enum-devices /problem
>> W:\elish\fix.cmd echo sc query elishrgpu
>> W:\elish\fix.cmd echo sc query elishgpu
>> W:\elish\fix.cmd echo type C:\Windows\elish-gpu-kmd.log
>> W:\elish\fix.cmd echo echo ==== fix done
type W:\elish\fix.cmd
> W:\elish\fixrun.cmd echo call C:\elish\fix.cmd ^> C:\elish\fix.log 2^>^&1
if exist W:\elish\fix.log copy /y W:\elish\fix.log W:\elish\fix-w1.log
if exist W:\Windows\elish-gpu-kmd.log copy /y W:\Windows\elish-gpu-kmd.log W:\elish\kmd-w1.log
reg load HKLM\ESYS W:\Windows\System32\config\SYSTEM
reg add HKLM\ESYS\ControlSet001\Services\elishgpu /v Start /t REG_DWORD /d 4 /f
reg query HKLM\ESYS\ControlSet001\Services\elishgpu /v Start
set K=HKLM\ESYS\ControlSet001\Services\elishfix
reg add %K% /v Type /t REG_DWORD /d 16 /f
reg add %K% /v Start /t REG_DWORD /d 2 /f
reg add %K% /v ErrorControl /t REG_DWORD /d 0 /f
reg add %K% /v ImagePath /t REG_EXPAND_SZ /d "%%SystemRoot%%\System32\cmd.exe /c start /min C:\elish\fixrun.cmd" /f
reg add %K% /v ObjectName /t REG_SZ /d LocalSystem /f
reg unload HKLM\ESYS
echo w1b install staged
:end
fsutil volume dismount W:
fsutil volume dismount S:
echo step done > con
