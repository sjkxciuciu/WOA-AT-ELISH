@echo off
setlocal EnableExtensions
cd /d X:\elish
set "DEST=W:\Windows\System32\drivers"
set "BACKUP=W:\ElishDrivers\WiFi\firmware-backup-before-stock-test"
set "SOURCE=X:\elish\wifi\stock"
set "NAMES=m3.bin bdwlan.elf bdwlan.e11 bdwlan.e12 bdwlan.e13 bdwlan.e14 bdwlan.e15 bdwlan.e16 bdwlan.e17 bdwlan.e18"

call X:\elish\wifi\verify-target.cmd || goto :stop
if exist "%BACKUP%" goto :existing
if not exist "%SOURCE%\amss20.bin" goto :missing
if not exist "%DEST%\wlanfw20.mbn" goto :missing
for %%F in (%NAMES%) do (
  if not exist "%SOURCE%\%%F" goto :missing
  if not exist "%DEST%\%%F" goto :missing
)

mkdir "%BACKUP%" || goto :stop
copy /b /y "%DEST%\wlanfw20.mbn" "%BACKUP%\wlanfw20.mbn" >nul || goto :rollback
fc /b "%DEST%\wlanfw20.mbn" "%BACKUP%\wlanfw20.mbn" >nul || goto :rollback
for %%F in (%NAMES%) do (
  copy /b /y "%DEST%\%%F" "%BACKUP%\%%F" >nul || goto :rollback
  fc /b "%DEST%\%%F" "%BACKUP%\%%F" >nul || goto :rollback
)

copy /b /y "%SOURCE%\amss20.bin" "%DEST%\wlanfw20.mbn" >nul || goto :rollback
fc /b "%SOURCE%\amss20.bin" "%DEST%\wlanfw20.mbn" >nul || goto :rollback
for %%F in (%NAMES%) do (
  copy /b /y "%SOURCE%\%%F" "%DEST%\%%F" >nul || goto :rollback
  fc /b "%SOURCE%\%%F" "%DEST%\%%F" >nul || goto :rollback
)
echo Stock Wi-Fi firmware installed. Original files saved in %BACKUP%.
echo Reboot Windows to test QCA639x. If it fails, use the prepared restore WinPE image.
goto :end

:rollback
echo STOP: a copy or comparison failed. Restoring original firmware now.
if exist "%BACKUP%\wlanfw20.mbn" copy /b /y "%BACKUP%\wlanfw20.mbn" "%DEST%\wlanfw20.mbn" >nul
for %%F in (%NAMES%) do if exist "%BACKUP%\%%F" copy /b /y "%BACKUP%\%%F" "%DEST%\%%F" >nul
echo Check restore output; do not boot Windows until all files are verified.
goto :end
:existing
echo STOP: backup directory already exists. No file changed.
goto :end
:missing
echo STOP: required firmware file is absent. No file changed.
goto :end
:stop
echo STOP: disk or partition validation failed. No file changed.
:end
