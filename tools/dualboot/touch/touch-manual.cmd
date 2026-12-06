@echo off
rem elish: bind nt36xxx to ACPI\NTTS3652 by writing the offline registry
rem directly.  DISM /image /add-driver fails in this WinPE with 0x80004002
rem (E_NOINTERFACE; touchdism photo), and its negative exit code slipped past
rem "if errorlevel 1", so no package ever reached the driver store.  Same disk
rem checks as before; writes only to disk 0 partitions 35/36.
cd /d X:\elish
set ESP_OFF=145549688832
set WIN_OFF=146086559744
set HIDCLASS={745a17a0-74d3-11d0-b6fe-00a0c90f57da}

rawdisk find 61880320 > X:\elish\find.txt
find "PhysicalDrive0: 4096-byte sectors, 61880320 LBAs  <== match" X:\elish\find.txt >nul || goto :bad_disk
diskpart /s X:\elish\dp-check.txt > X:\elish\dp-check.log
find "%ESP_OFF%" X:\elish\dp-check.log >nul || goto :bad_disk
find "%WIN_OFF%" X:\elish\dp-check.log >nul || goto :bad_disk
diskpart /s X:\elish\dp-letters.txt > X:\elish\dp-letters.log
if not exist W:\Windows\System32\ntoskrnl.exe goto :bad_win
echo ==== elish touch: manual driver binding ====

copy /y X:\elish\touch\nt36xxx.sys W:\Windows\System32\drivers\nt36xxx.sys >nul || goto :bad_copy
copy /y X:\elish\touch\novatek_ts_fw.bin W:\Windows\System32\drivers\novatek_ts_fw.bin >nul || goto :bad_copy
copy /y X:\elish\touch\nt36xxx.inf W:\Windows\INF\oem99.inf >nul || goto :bad_copy
echo [copy] sys, firmware, inf in place

reg load HKLM\ESYS W:\Windows\System32\config\SYSTEM >nul || goto :bad_reg
set S=HKLM\ESYS\ControlSet001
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
reg add "%C%" /v DriverVersion /t REG_SZ /d "26.10.25.4" /f >nul
reg add "%C%" /v DriverDate /t REG_SZ /d "10-25-2026" /f >nul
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

echo --- Enum\ACPI\NTTS3652\1
reg query "%E%" /v Service | find "REG_"
reg query "%E%" /v Driver | find "REG_"
reg query "%E%" /v UpperFilters | find "REG_"
reg query "%E%" /v ConfigFlags | find "REG_"
echo --- Services\nt36xxx
reg query "%S%\Services\nt36xxx" /v ImagePath | find "REG_"
echo --- driver key
reg query "%C%" /v NVTFWImagePath | find "REG_"
reg unload HKLM\ESYS >nul
dir W:\Windows\System32\drivers\nt36xxx.sys W:\Windows\System32\drivers\novatek_ts_fw.bin | find "/"
echo ==== MANUAL BIND DONE ====
goto :end

:bad_disk
echo ==== STOP: disk 0 / partition offsets do not match, nothing written ====
goto :end
:bad_win
echo ==== STOP: W: has no Windows ====
goto :end
:bad_copy
echo ==== STOP: copy to W: failed ====
goto :end
:bad_reg
echo ==== STOP: could not load the offline SYSTEM hive ====
goto :end
:end
echo ==== end ====
