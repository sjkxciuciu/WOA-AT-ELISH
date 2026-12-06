wpeinit
reg add "HKCU\Console" /v FaceName /t REG_SZ /d "Consolas" /f >nul
reg add "HKCU\Console" /v FontFamily /t REG_DWORD /d 54 /f >nul
reg add "HKCU\Console" /v FontSize /t REG_DWORD /d 1572864 /f >nul
reg add "HKCU\Console" /v FontWeight /t REG_DWORD /d 400 /f >nul
rem elish: put the 2026-10-25 LUN0 GPT back (only if sda holds the planned new GPT)
start "elish gpt rollback" cmd /k X:\elish\gpt-rollback.cmd

