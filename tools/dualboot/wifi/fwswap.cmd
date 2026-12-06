@echo off
rem elish: replace the Wi-Fi firmware that came with the Huawei QCA639x
rem driver package (wlanfw20.mbn, m3.bin, bdwlan.*) with the tablet's own
rem files from the stock ROM (modem.img /image/qca6390, extracted read-only to
rem D:\win11arm\wifi-qca6390-elish-fw).  amss20.bin takes the Windows name
rem wlanfw20.mbn.  The originals are kept once in W:\ElishDrivers\fw-orig
rem (restore = copy them back).  Run after qclog.cmd (drive letters set).
set D=W:\Windows\System32\drivers
set N=X:\elish\fw
set B=W:\ElishDrivers\fw-orig
set R=S:\elish\result.txt
if not exist %D%\qcwlan6800sc81.sys goto :no_driver

if not exist %B% (
  mkdir %B%
  for %%f in (wlanfw20.mbn m3.bin bdwlan.elf bdwlan.e11 bdwlan.e12 bdwlan.e13 bdwlan.e14 bdwlan.e15 bdwlan.e16 bdwlan.e17 bdwlan.e18) do copy /y %D%\%%f %B%\%%f >nul || goto :bad_backup
)
copy /y %N%\amss20.bin %D%\wlanfw20.mbn >nul || goto :bad_copy
for %%f in (m3.bin bdwlan.elf bdwlan.e11 bdwlan.e12 bdwlan.e13 bdwlan.e14 bdwlan.e15 bdwlan.e16 bdwlan.e17 bdwlan.e18) do copy /y %N%\%%f %D%\%%f >nul || goto :bad_copy
rem WinPE has no fc.exe: check sizes instead (stock files differ in size
rem from the Huawei ones: 4352144 / 266684 / 57868 bytes).
for %%f in (%D%\wlanfw20.mbn) do if not "%%~zf"=="4352144" goto :bad_copy
for %%f in (%D%\m3.bin) do if not "%%~zf"=="266684" goto :bad_copy
for %%f in (%D%\bdwlan.elf) do if not "%%~zf"=="57868" goto :bad_copy
>> %R% echo.
>> %R% echo ==== fwswap: stock elish Wi-Fi firmware installed (originals in W:\ElishDrivers\fw-orig) ====
echo ==== fwswap: stock elish Wi-Fi firmware installed, originals kept in W:\ElishDrivers\fw-orig ====
goto :eof

:no_driver
echo ==== fwswap STOP: qcwlan is not installed in W: ====
goto :eof
:bad_backup
echo ==== fwswap STOP: could not back up the original firmware, nothing replaced ====
goto :eof
:bad_copy
echo ==== fwswap STOP: copy/verify failed; restore from %B% ====
>> %R% echo ==== fwswap FAILED ====
goto :eof
