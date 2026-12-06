@echo off
rem elish one-click installer: drivers for the freshly applied Windows on W:.
rem Touch (nt36xxx) and Bluetooth (elishbt) are bound by writing the offline
rem SYSTEM hive directly (DISM /add-driver fails in this WinPE), as
rem touch-manual.cmd and bt-install.cmd do on the first tablet.  Wi-Fi (the
rem signed Huawei QCA639x package) is installed by pnputil from
rem SetupComplete.cmd on the first boot, which then sets the Wi-Fi country.
rem Called by installer.cmd with LOG and ARG_C set; exit 1 on any failure.
set D=W:\Windows\System32\drivers
set HIDCLASS={745a17a0-74d3-11d0-b6fe-00a0c90f57da}
set SYSCLASS={4d36e97d-e325-11ce-bfc1-08002be10318}

copy /y X:\elish\touch\nt36xxx.sys %D%\nt36xxx.sys >nul || exit /b 1
copy /y X:\elish\touch\novatek_ts_fw.bin %D%\novatek_ts_fw.bin >nul || exit /b 1
copy /y X:\elish\touch\nt36xxx.inf W:\Windows\INF\oem99.inf >nul || exit /b 1
copy /y X:\elish\bt\elishbt.sys %D%\elishbt.sys >nul || exit /b 1
copy /y X:\elish\bt\htbtfw20.tlv %D%\htbtfw20.tlv >nul || exit /b 1
copy /y X:\elish\bt\htnv20.bin %D%\htnv20.bin >nul || exit /b 1
copy /y X:\elish\bt\elishbt.inf W:\Windows\INF\oem98.inf >nul || exit /b 1
copy /y X:\elish\bl\elishbl.sys %D%\elishbl.sys >nul || exit /b 1
copy /y X:\elish\bl\elishbl.inf W:\Windows\INF\oem97.inf >nul || exit /b 1
copy /y X:\elish\bl\brightness.exe W:\Users\Public\Desktop\Brightness.exe >nul || exit /b 1
xcopy /e /i /q /y X:\elish\wifi W:\elish\wifi >nul || exit /b 1
mkdir W:\Windows\Setup\Scripts 2>nul
(echo @echo off
 echo pnputil /add-driver C:\elish\wifi\qcwlan6800sc8180.inf /install ^> C:\elish\wifi-install.log 2^>^&1
 rem No RTC: the clock restarts at 2022-05 on every boot, which fails certificate
 rem checks.  At each boot move it to at least the package date, then sync it.
 echo sc config w32time start= auto ^>^> C:\elish\wifi-install.log 2^>^&1
 echo schtasks /create /f /tn ElishClock /sc onstart /ru SYSTEM /tr "powershell -NoProfile -Command if ((Get-Date) -lt [datetime]'2026-10-31') { Set-Date -Date '2026-10-31 12:00' }; w32tm /resync /force" ^>^> C:\elish\wifi-install.log 2^>^&1
 echo powershell -NoProfile -Command "Get-ChildItem 'HKLM:\SYSTEM\CurrentControlSet\Control\Class\{4d36e972-e325-11ce-bfc1-08002be10318}' -EA 0 | Where-Object { (Get-ItemProperty $_.PSPath -EA 0).MatchingDeviceId -like 'pci\ven_17cb*' } | ForEach-Object { Set-ItemProperty $_.PSPath CountryName '%ARG_C%'; Set-ItemProperty $_.PSPath Ch1213_options 1 -Type DWord }" ^>^> C:\elish\wifi-install.log 2^>^&1
) > W:\Windows\Setup\Scripts\SetupComplete.cmd
echo drivers copied, SetupComplete.cmd written >> %LOG%

reg load HKLM\ESYS W:\Windows\System32\config\SYSTEM >nul || exit /b 1
set S=HKLM\ESYS\ControlSet001
reg add %S%\Services\mountmgr /v NoAutoMount /t REG_DWORD /d 1 /f >nul

rem ---- touch: ACPI\NTTS3652 -> nt36xxx (+ mshidkmdf) ----
set E=%S%\Enum\ACPI\NTTS3652\1
set C=%S%\Control\Class\%HIDCLASS%\0099
reg add "%S%\Services\nt36xxx" /v Type /t REG_DWORD /d 1 /f >nul
reg add "%S%\Services\nt36xxx" /v Start /t REG_DWORD /d 3 /f >nul
reg add "%S%\Services\nt36xxx" /v ErrorControl /t REG_DWORD /d 1 /f >nul
reg add "%S%\Services\nt36xxx" /v ImagePath /t REG_EXPAND_SZ /d "\SystemRoot\System32\drivers\nt36xxx.sys" /f >nul
reg add "%S%\Services\nt36xxx" /v DisplayName /t REG_SZ /d "Novatek nt36523 SPI Driver" /f >nul
reg add "%S%\Services\nt36xxx" /v Group /t REG_SZ /d "Base" /f >nul
reg add "%C%" /v DriverDesc /t REG_SZ /d "Novatek nt36523 SPI" /f >nul
reg add "%C%" /v ProviderName /t REG_SZ /d "Renegade Project" /f >nul
reg add "%C%" /v DriverVersion /t REG_SZ /d "26.10.26.8" /f >nul
reg add "%C%" /v DriverDate /t REG_SZ /d "10-26-2026" /f >nul
reg add "%C%" /v MatchingDeviceId /t REG_SZ /d "acpi\ntts3652" /f >nul
reg add "%C%" /v InfPath /t REG_SZ /d "oem99.inf" /f >nul
reg add "%C%" /v InfSection /t REG_SZ /d "TchDriver_Device.NT" /f >nul
reg add "%C%" /v NVTFWImagePath /t REG_SZ /d "C:\Windows\System32\drivers\novatek_ts_fw.bin" /f >nul
reg add "%E%" /v Service /t REG_SZ /d nt36xxx /f >nul
reg add "%E%" /v Class /t REG_SZ /d HIDClass /f >nul
reg add "%E%" /v ClassGUID /t REG_SZ /d %HIDCLASS% /f >nul
reg add "%E%" /v Driver /t REG_SZ /d %HIDCLASS%\0099 /f >nul
reg add "%E%" /v Mfg /t REG_SZ /d Novatek /f >nul
reg add "%E%" /v DeviceDesc /t REG_SZ /d "Novatek nt36523 SPI" /f >nul
reg add "%E%" /v UpperFilters /t REG_MULTI_SZ /d mshidkmdf /f >nul
reg add "%E%" /v ConfigFlags /t REG_DWORD /d 0 /f >nul

rem ---- Bluetooth: ACPI\ELSH0B10 -> elishbt ----
set E=%S%\Enum\ACPI\ELSH0B10\1
set C=%S%\Control\Class\%SYSCLASS%\9999
reg add "%S%\Services\elishbt" /v Type /t REG_DWORD /d 1 /f >nul
reg add "%S%\Services\elishbt" /v Start /t REG_DWORD /d 3 /f >nul
reg add "%S%\Services\elishbt" /v ErrorControl /t REG_DWORD /d 1 /f >nul
reg add "%S%\Services\elishbt" /v ImagePath /t REG_EXPAND_SZ /d "\SystemRoot\System32\drivers\elishbt.sys" /f >nul
reg add "%S%\Services\elishbt" /v DisplayName /t REG_SZ /d "elish QCA6390 Bluetooth transport" /f >nul
reg add "%S%\Services\elishbt\Parameters\Wdf" /v KmdfLibraryVersion /t REG_SZ /d 1.15 /f >nul
reg add "%C%" /v DriverDesc /t REG_SZ /d "QCA6390 Bluetooth UART transport (elish)" /f >nul
reg add "%C%" /v ProviderName /t REG_SZ /d "elish port" /f >nul
reg add "%C%" /v DriverVersion /t REG_SZ /d "26.10.28.11" /f >nul
reg add "%C%" /v DriverDate /t REG_SZ /d "10-28-2026" /f >nul
reg add "%C%" /v MatchingDeviceId /t REG_SZ /d "acpi\elsh0b10" /f >nul
reg add "%C%" /v InfPath /t REG_SZ /d "oem98.inf" /f >nul
reg add "%C%" /v InfSection /t REG_SZ /d "ElishBt.NT" /f >nul
reg add "%C%" /v ElishBtFwDir /t REG_SZ /d "C:\Windows\System32\drivers" /f >nul
reg add "%E%" /v Service /t REG_SZ /d elishbt /f >nul
reg add "%E%" /v Class /t REG_SZ /d System /f >nul
reg add "%E%" /v ClassGUID /t REG_SZ /d %SYSCLASS% /f >nul
reg add "%E%" /v Driver /t REG_SZ /d %SYSCLASS%\9999 /f >nul
reg add "%E%" /v Mfg /t REG_SZ /d "Qualcomm (elish port)" /f >nul
reg add "%E%" /v DeviceDesc /t REG_SZ /d "QCA6390 Bluetooth UART transport (elish)" /f >nul
reg add "%E%" /v ConfigFlags /t REG_DWORD /d 0 /f >nul

rem ---- backlight: ACPI\ELSH0B12 -> elishbl ----
set E=%S%\Enum\ACPI\ELSH0B12\1
set C=%S%\Control\Class\%SYSCLASS%\9998
reg add "%S%\Services\elishbl" /v Type /t REG_DWORD /d 1 /f >nul
reg add "%S%\Services\elishbl" /v Start /t REG_DWORD /d 3 /f >nul
reg add "%S%\Services\elishbl" /v ErrorControl /t REG_DWORD /d 1 /f >nul
reg add "%S%\Services\elishbl" /v ImagePath /t REG_EXPAND_SZ /d "\SystemRoot\System32\drivers\elishbl.sys" /f >nul
reg add "%S%\Services\elishbl" /v DisplayName /t REG_SZ /d "elish KTZ8866 display backlight" /f >nul
reg add "%S%\Services\elishbl\Parameters\Wdf" /v KmdfLibraryVersion /t REG_SZ /d 1.15 /f >nul
reg add "%C%" /v DriverDesc /t REG_SZ /d "elish KTZ8866 display backlight" /f >nul
reg add "%C%" /v ProviderName /t REG_SZ /d "elish" /f >nul
reg add "%C%" /v DriverVersion /t REG_SZ /d "26.10.29.1" /f >nul
reg add "%C%" /v DriverDate /t REG_SZ /d "10-29-2026" /f >nul
reg add "%C%" /v MatchingDeviceId /t REG_SZ /d "acpi\elsh0b12" /f >nul
reg add "%C%" /v InfPath /t REG_SZ /d "oem97.inf" /f >nul
reg add "%C%" /v InfSection /t REG_SZ /d "ElishBl_Install.NT" /f >nul
reg add "%E%" /v Service /t REG_SZ /d elishbl /f >nul
reg add "%E%" /v Class /t REG_SZ /d System /f >nul
reg add "%E%" /v ClassGUID /t REG_SZ /d %SYSCLASS% /f >nul
reg add "%E%" /v Driver /t REG_SZ /d %SYSCLASS%\9998 /f >nul
reg add "%E%" /v Mfg /t REG_SZ /d "elish" /f >nul
reg add "%E%" /v DeviceDesc /t REG_SZ /d "elish KTZ8866 display backlight" /f >nul
reg add "%E%" /v ConfigFlags /t REG_DWORD /d 0 /f >nul

reg query "%S%\Services\nt36xxx" /v ImagePath >nul || (reg unload HKLM\ESYS >nul & exit /b 1)
reg query "%S%\Services\elishbt" /v ImagePath >nul || (reg unload HKLM\ESYS >nul & exit /b 1)
reg query "%S%\Services\elishbl" /v ImagePath >nul || (reg unload HKLM\ESYS >nul & exit /b 1)
reg unload HKLM\ESYS >nul
echo touch + bluetooth + backlight bound, NoAutoMount set >> %LOG%
echo [drivers] touch, Bluetooth, backlight bound; Wi-Fi on first boot
exit /b 0
