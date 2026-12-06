wpeinit
rem elish: larger TrueType console font for new windows, then run the
rem hardware report in its own window.  No keyboard or touch input is needed.
reg add "HKCU\Console" /v FaceName /t REG_SZ /d "Consolas" /f >nul
reg add "HKCU\Console" /v FontFamily /t REG_DWORD /d 54 /f >nul
reg add "HKCU\Console" /v FontSize /t REG_DWORD /d 1572864 /f >nul
reg add "HKCU\Console" /v FontWeight /t REG_DWORD /d 400 /f >nul
start "elish diag" cmd /k X:\Windows\System32\elish-diag.cmd
