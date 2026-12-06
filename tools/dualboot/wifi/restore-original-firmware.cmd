@echo off
setlocal EnableExtensions
cd /d X:\elish
set "DEST=W:\Windows\System32\drivers"
set "BACKUP=W:\ElishDrivers\WiFi\firmware-backup-before-stock-test"
set "NAMES=wlanfw20.mbn m3.bin bdwlan.elf bdwlan.e11 bdwlan.e12 bdwlan.e13 bdwlan.e14 bdwlan.e15 bdwlan.e16 bdwlan.e17 bdwlan.e18"

call X:\elish\wifi\verify-target.cmd || goto :stop
for %%F in (%NAMES%) do if not exist "%BACKUP%\%%F" goto :missing
for %%F in (%NAMES%) do (
  copy /b /y "%BACKUP%\%%F" "%DEST%\%%F" >nul || goto :failed
  fc /b "%BACKUP%\%%F" "%DEST%\%%F" >nul || goto :failed
)
echo Original Windows Wi-Fi firmware restored and compared byte-for-byte.
goto :end
:missing
echo STOP: backup is incomplete. No file changed.
goto :end
:failed
echo STOP: restore failed. Do not boot Windows until files are verified.
goto :end
:stop
echo STOP: disk or partition validation failed. No file changed.
:end
