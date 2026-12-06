@echo off
rem elish WinPE hardware report v1.
rem Collects device/driver status and disks into X:\elish\report.txt, splits it
rem into 48-line pages and shows each page for 40 seconds, forever, so it can be
rem photographed without any input.  This WinPE has no timeout.exe or
rem findstr.exe, so ping provides the delay and chained find /v the filtering.
setlocal EnableExtensions EnableDelayedExpansion
title elish WinPE diag
mode con cols=96 lines=56
set D=X:\elish
if not exist %D% mkdir %D%
del /q %D%\*.txt 2>nul
cls
echo Collecting hardware report, please wait...

> %D%\report.txt (
  echo ===== elish WinPE hardware report v3 =====
  ver
  echo.
  echo ----- touch SPI probe [ElishSpiProbe] -----
)
rem v3: this WinPE has no sc.exe, and a missing command inside a pipe ends
rem the whole batch.  ElishSpiProbe is registered in the WIM's offline SYSTEM
rem hive as a system-start driver, so the kernel already ran it at boot; only
rem its result is read here.
reg query HKLM\SYSTEM\CurrentControlSet\Services\ElishSpiProbe /v Start >> %D%\report.txt 2>&1
reg query HKLM\SYSTEM\CurrentControlSet\Services\ElishSpiProbe\Parameters /v Result >> %D%\report.txt 2>&1
>> %D%\report.txt echo.
>> %D%\report.txt echo ----- counts -----
set ALL=?
set BAD=?
for /f %%C in ('pnputil /enum-devices /connected ^| find /c "Instance ID"') do set ALL=%%C
for /f %%C in ('pnputil /enum-devices /problem ^| find /c "Instance ID"') do set BAD=%%C
>> %D%\report.txt echo connected devices: !ALL!    devices with problems: !BAD!
>> %D%\report.txt echo.
>> %D%\report.txt echo ----- disks and volumes (diskpart) -----
diskpart /s X:\Windows\System32\elish-disk.txt >> %D%\report.txt 2>&1
>> %D%\report.txt echo.
>> %D%\report.txt echo ----- devices with problems -----
pnputil /enum-devices /problem | find /v "Class GUID" | find /v "Class Name" | find /v "Manufacturer Name" | find /v "Driver Name" | find /v "Status:" | find /v "PnP Utility" >> %D%\report.txt 2>&1
>> %D%\report.txt echo.
>> %D%\report.txt echo ----- end of report -----

set /a LINE=0, PAGE=1
for /f "usebackq delims=" %%L in ("%D%\report.txt") do (
  >> "%D%\page!PAGE!.txt" echo(%%L
  set /a LINE+=1
  if !LINE! geq 48 set /a LINE=0, PAGE+=1
)
if !LINE! equ 0 set /a PAGE-=1
set PAGES=!PAGE!

:show
for /l %%P in (1,1,%PAGES%) do (
  cls
  echo ==== page %%P of %PAGES% ==== photograph this page; next page in 40 s
  type "%D%\page%%P.txt"
  ping -n 41 127.0.0.1 >nul
)
goto show
