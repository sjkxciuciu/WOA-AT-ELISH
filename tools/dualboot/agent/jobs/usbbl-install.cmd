rem usbv1: install the backlight driver (elishbl.sys, ACPI\ELSH0B12) by writing
rem the offline registry like bt-install.cmd, put the brightness app on the
rem public desktop.  The 10-30 reinstall has no GPU-stage settings left to undo.
rem The USB host needs no driver: Windows' inbox xHCI binds to ACPI\PNP0D10 by
rem itself.  Boot Windows with UEFI usbv1 afterwards.
set SYSCLASS={4d36e97d-e325-11ce-bfc1-08002be10318}
if not exist X:\elish\bl\elishbl.sys (echo no elishbl in this ramdisk & goto :eof)
X:\elish\acpiname.exe -table ELUS
X:\elish\acpiname.exe SOSI
copy /y X:\elish\bl\elishbl.sys W:\Windows\System32\drivers\elishbl.sys
copy /y X:\elish\bl\elishbl.inf W:\Windows\INF\oem97.inf
copy /y X:\elish\bl\brightness.exe W:\Users\Public\Desktop\Brightness.exe
mkdir W:\elish 2>nul
copy /y X:\elish\bl\brightness.exe W:\elish\brightness.exe
reg load HKLM\ESYS W:\Windows\System32\config\SYSTEM
set S=HKLM\ESYS\ControlSet001
set E=%S%\Enum\ACPI\ELSH0B12\1
set C=%S%\Control\Class\%SYSCLASS%\9998
reg add "%S%\Services\elishbl" /v Type /t REG_DWORD /d 1 /f
reg add "%S%\Services\elishbl" /v Start /t REG_DWORD /d 3 /f
reg add "%S%\Services\elishbl" /v ErrorControl /t REG_DWORD /d 1 /f
reg add "%S%\Services\elishbl" /v ImagePath /t REG_EXPAND_SZ /d "\SystemRoot\System32\drivers\elishbl.sys" /f
reg add "%S%\Services\elishbl" /v DisplayName /t REG_SZ /d "elish KTZ8866 display backlight" /f
reg add "%S%\Services\elishbl\Parameters\Wdf" /v KmdfLibraryVersion /t REG_SZ /d 1.15 /f
reg add "%C%" /v DriverDesc /t REG_SZ /d "elish KTZ8866 display backlight" /f
reg add "%C%" /v ProviderName /t REG_SZ /d "elish" /f
reg add "%C%" /v DriverVersion /t REG_SZ /d "26.10.29.1" /f
reg add "%C%" /v DriverDate /t REG_SZ /d "10-29-2026" /f
reg add "%C%" /v MatchingDeviceId /t REG_SZ /d "acpi\elsh0b12" /f
reg add "%C%" /v InfPath /t REG_SZ /d "oem97.inf" /f
reg add "%C%" /v InfSection /t REG_SZ /d "ElishBl_Install.NT" /f
reg add "%E%" /v Service /t REG_SZ /d elishbl /f
reg add "%E%" /v Class /t REG_SZ /d System /f
reg add "%E%" /v ClassGUID /t REG_SZ /d %SYSCLASS% /f
reg add "%E%" /v Driver /t REG_SZ /d %SYSCLASS%\9998 /f
reg add "%E%" /v Mfg /t REG_SZ /d "elish" /f
reg add "%E%" /v DeviceDesc /t REG_SZ /d "elish KTZ8866 display backlight" /f
reg add "%E%" /v ConfigFlags /t REG_DWORD /d 0 /f
reg query "%E%"
reg unload HKLM\ESYS
dir W:\Users\Public\Desktop\Brightness.exe W:\Windows\System32\drivers\elishbl.sys
echo usbbl-install done
rem Flush the esp before the user cuts power (FAT cache).
fsutil volume dismount S:
echo step done > con
