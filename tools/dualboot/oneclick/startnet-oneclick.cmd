wpeinit
reg add "HKCU\Console" /v FaceName /t REG_SZ /d "Consolas" /f >nul
reg add "HKCU\Console" /v FontFamily /t REG_DWORD /d 54 /f >nul
reg add "HKCU\Console" /v FontSize /t REG_DWORD /d 1572864 /f >nul
reg add "HKCU\Console" /v FontWeight /t REG_DWORD /d 400 /f >nul
rem elish: one-click installer round
start "elish installer" cmd /k X:\elish\installer.cmd