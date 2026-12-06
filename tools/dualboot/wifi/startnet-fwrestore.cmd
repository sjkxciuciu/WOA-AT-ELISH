wpeinit
reg add "HKCU\Console" /v FaceName /t REG_SZ /d "Consolas" /f >nul
reg add "HKCU\Console" /v FontFamily /t REG_DWORD /d 54 /f >nul
reg add "HKCU\Console" /v FontSize /t REG_DWORD /d 1048576 /f >nul
reg add "HKCU\Console" /v FontWeight /t REG_DWORD /d 400 /f >nul
rem elish: touch diagnostics (writes only disk 0 partitions 35/36)
start "elish wifi fw restore" cmd /k "X:\elish\qclog.cmd & X:\elish\fwrestore.cmd"