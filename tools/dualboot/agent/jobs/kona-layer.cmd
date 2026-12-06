rem Install the next Qualcomm driver layer (X:\elish\kona\layer, one .inf per
rem driver) from the one-shot service, one change per boot, on UEFI gpuv9.
if not exist X:\elish\kona\layer (echo no layer in this ramdisk & goto :eof)
rmdir /s /q W:\elish\kona\layer 2>nul
mkdir W:\elish\kona\layer 2>nul
xcopy /e /i /q /y X:\elish\kona\layer W:\elish\kona\layer >nul
copy /y X:\elish\kona\pep\elish-test.cer W:\elish\kona\layer\elish-test.cer >nul
> W:\elish\fix.cmd echo sc delete elishfix
>> W:\elish\fix.cmd echo ping -n 60 127.0.0.1
>> W:\elish\fix.cmd echo powershell -NoProfile -Command "Set-Date -Date '2026-10-31 12:00'"
>> W:\elish\fix.cmd echo certutil -addstore -f Root C:\elish\kona\layer\elish-test.cer
>> W:\elish\fix.cmd echo certutil -addstore -f TrustedPublisher C:\elish\kona\layer\elish-test.cer
>> W:\elish\fix.cmd echo ping -n 10 127.0.0.1
for /r W:\elish\kona\layer %%I in (*.inf) do >> W:\elish\fix.cmd echo pnputil /add-driver "C:%%~pnxI" /install
>> W:\elish\fix.cmd echo pnputil /enum-drivers /class System
>> W:\elish\fix.cmd echo ping -n 30 127.0.0.1
>> W:\elish\fix.cmd echo pnputil /enum-devices /problem
> W:\elish\fixrun.cmd echo call C:\elish\fix.cmd ^> C:\elish\fix.log 2^>^&1
type W:\elish\fix.cmd
reg load HKLM\ESYS W:\Windows\System32\config\SYSTEM
set K=HKLM\ESYS\ControlSet001\Services\elishfix
reg add %K% /v Type /t REG_DWORD /d 16 /f
reg add %K% /v Start /t REG_DWORD /d 2 /f
reg add %K% /v ErrorControl /t REG_DWORD /d 0 /f
reg add %K% /v ImagePath /t REG_EXPAND_SZ /d "%%SystemRoot%%\System32\cmd.exe /c start /min C:\elish\fixrun.cmd" /f
reg add %K% /v ObjectName /t REG_SZ /d LocalSystem /f
reg unload HKLM\ESYS
echo kona-layer staged
rem Flush the volumes before the user cuts power (file system caches).
fsutil volume dismount W:
fsutil volume dismount S:
echo step done > con
