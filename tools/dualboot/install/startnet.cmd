wpeinit
reg add "HKCU\Console" /v FaceName /t REG_SZ /d "Consolas" /f >nul
reg add "HKCU\Console" /v FontFamily /t REG_DWORD /d 54 /f >nul
reg add "HKCU\Console" /v FontSize /t REG_DWORD /d 1572864 /f >nul
reg add "HKCU\Console" /v FontWeight /t REG_DWORD /d 400 /f >nul
rem elish: staged Windows install round (writes only disk 0 partitions 35/36)
start "elish install" cmd /k X:\elish\install.cmd