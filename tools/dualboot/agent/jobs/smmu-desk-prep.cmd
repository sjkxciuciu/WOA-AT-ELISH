rem One boot per qcsmmu experiment: boot gpuv20 with the MMU1 device disabled, so Windows
rem reaches the desktop without starting qcsmmu; the user double-clicks start-test.cmd on the
rem desktop, the elishdesk service then enables MMU1 (pnputil /enable-device) and qcsmmu
rem starts in front of the user, on a quiet desktop where the bars are not repainted.
rem Also installs the PEP from X:\elish\pepc.  Log: C:\elish\desk.log.
set F=W:\Windows\System32\DriverStore\FileRepository\qcpep.wd8250.inf_arm64_5946bbfc6d49db89
set ID=ACPI\VEN_QCOM^&DEV_2509^&SUBSYS_MTP08250^&REV_0002\1
if not exist %F%\qcpep8250.sys (echo driver store path missing & goto :end)
copy /y X:\elish\pepc\qcpep8250.sys %F%\qcpep8250.sys
dir %F%\qcpep8250.sys
if exist W:\elish\go.txt del W:\elish\go.txt
> W:\elish\deskwait.cmd echo :wait
>> W:\elish\deskwait.cmd echo if exist C:\elish\go.txt goto go
>> W:\elish\deskwait.cmd echo ping -n 3 127.0.0.1 ^>nul
>> W:\elish\deskwait.cmd echo goto wait
>> W:\elish\deskwait.cmd echo :go
>> W:\elish\deskwait.cmd echo del C:\elish\go.txt
>> W:\elish\deskwait.cmd echo echo go %%date%% %%time%%
>> W:\elish\deskwait.cmd echo pnputil /enable-device "ACPI\VEN_QCOM&DEV_2509&SUBSYS_MTP08250&REV_0002\1"
>> W:\elish\deskwait.cmd echo pnputil /enum-devices /instanceid "ACPI\VEN_QCOM&DEV_2509&SUBSYS_MTP08250&REV_0002\1"
>> W:\elish\deskwait.cmd echo sc query qcsmmu
>> W:\elish\deskwait.cmd echo goto wait
type W:\elish\deskwait.cmd
> W:\elish\deskrun.cmd echo call C:\elish\deskwait.cmd ^> C:\elish\desk.log 2^>^&1
> W:\elish\start-test.cmd echo echo go^> C:\elish\go.txt
for /d %%U in (W:\Users\*) do if exist "%%U\Desktop" copy /y W:\elish\start-test.cmd "%%U\Desktop\"
dir /s /b W:\Users\start-test.cmd
reg load HKLM\ESYS W:\Windows\System32\config\SYSTEM
reg query "HKLM\ESYS\ControlSet001\Enum\%ID%" /v ConfigFlags
rem CONFIGFLAG_DISABLED (1); keep the reinstall bit (0x20) if it is there.
reg add "HKLM\ESYS\ControlSet001\Enum\%ID%" /v ConfigFlags /t REG_DWORD /d 0x21 /f
set K=HKLM\ESYS\ControlSet001\Services\elishdesk
reg add %K% /v Type /t REG_DWORD /d 16 /f
reg add %K% /v Start /t REG_DWORD /d 2 /f
reg add %K% /v ErrorControl /t REG_DWORD /d 0 /f
reg add %K% /v ImagePath /t REG_EXPAND_SZ /d "%%SystemRoot%%\System32\cmd.exe /c start /min C:\elish\deskrun.cmd" /f
reg add %K% /v ObjectName /t REG_SZ /d LocalSystem /f
reg query "HKLM\ESYS\ControlSet001\Enum\%ID%" /v ConfigFlags
reg query HKLM\ESYS\ControlSet001\Services\qcsmmu
reg unload HKLM\ESYS
echo smmu desk staged
:end
fsutil volume dismount W:
fsutil volume dismount S:
echo step done > con
