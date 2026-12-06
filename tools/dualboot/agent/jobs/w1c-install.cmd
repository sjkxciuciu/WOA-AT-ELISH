rem W1c: update the existing root device (ROOT\DISPLAY\0000, ROOT\ELISHGPU) to elishrgpu 0.1.3
rem (every DDI traced, QueryAdapterInfo sizes/status logged, lenient caps, write-through log).
rem W1b: dxgkrnl called StartDevice then StopDevice with nothing logged in between.
rem One-shot elishfix: devcon update (forced) of ROOT\ELISHGPU, waits, then the kmd log.
if not exist X:\elish\gpukmd\elishrgpu.inf (echo no W1c package in the PE image & goto :end)
if not exist W:\elish\devcon.exe copy /y X:\elish\tools\devcon.exe W:\elish\devcon.exe
copy /y X:\elish\gpukmd\* W:\elish\gpukmd\
dir W:\elish\gpukmd
if exist W:\elish\fix.log copy /y W:\elish\fix.log W:\elish\fix-w1b.log
> W:\elish\fix.cmd echo sc delete elishfix
>> W:\elish\fix.cmd echo ping -n 45 127.0.0.1
>> W:\elish\fix.cmd echo powershell -NoProfile -Command "if ((Get-Date) -lt [datetime]'2026-11-14') { Set-Date -Date '2026-11-14 12:00' }"
>> W:\elish\fix.cmd echo echo ==== kmd log at boot (0.1.2 loaded at boot)
>> W:\elish\fix.cmd echo type C:\Windows\elish-gpu-kmd.log
>> W:\elish\fix.cmd echo echo ==== update render device
>> W:\elish\fix.cmd echo C:\elish\devcon.exe update C:\elish\gpukmd\elishrgpu.inf ROOT\ELISHGPU
>> W:\elish\fix.cmd echo ping -n 60 127.0.0.1
>> W:\elish\fix.cmd echo echo ==== devices after
>> W:\elish\fix.cmd echo pnputil /enum-devices /instanceid "ROOT\DISPLAY\0000" /drivers
>> W:\elish\fix.cmd echo sc query elishrgpu
>> W:\elish\fix.cmd echo echo ==== kmd log
>> W:\elish\fix.cmd echo type C:\Windows\elish-gpu-kmd.log
>> W:\elish\fix.cmd echo echo ==== fix done
type W:\elish\fix.cmd
> W:\elish\fixrun.cmd echo call C:\elish\fix.cmd ^> C:\elish\fix.log 2^>^&1
reg load HKLM\ESYS W:\Windows\System32\config\SYSTEM
set K=HKLM\ESYS\ControlSet001\Services\elishfix
reg add %K% /v Type /t REG_DWORD /d 16 /f
reg add %K% /v Start /t REG_DWORD /d 2 /f
reg add %K% /v ErrorControl /t REG_DWORD /d 0 /f
reg add %K% /v ImagePath /t REG_EXPAND_SZ /d "%%SystemRoot%%\System32\cmd.exe /c start /min C:\elish\fixrun.cmd" /f
reg add %K% /v ObjectName /t REG_SZ /d LocalSystem /f
reg query HKLM\ESYS\ControlSet001\Services\elishgpu /v Start
reg unload HKLM\ESYS
echo w1c install staged
:end
fsutil volume dismount W:
fsutil volume dismount S:
echo step done > con
