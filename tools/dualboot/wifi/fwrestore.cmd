@echo off
rem elish: put back the Wi-Fi firmware that came with the Huawei QCA639x
rem Windows driver package (kept by fwswap.cmd in W:\ElishDrivers\fw-orig).
rem With v167's BDF-to-SID fix the stock (Android) firmware boots but asks
rem for host memory in blocks the Windows driver rejects ("windows platform
rem rejects firmware mem request with large block size"); the package firmware
rem is the Windows build (WLAN.HST...V2_TO_X86).  Run after qclog.cmd.
set D=W:\Windows\System32\drivers
set B=W:\ElishDrivers\fw-orig
set R=S:\elish\result.txt
if not exist %B%\wlanfw20.mbn goto :no_backup
for %%f in (wlanfw20.mbn m3.bin bdwlan.elf bdwlan.e11 bdwlan.e12 bdwlan.e13 bdwlan.e14 bdwlan.e15 bdwlan.e16 bdwlan.e17 bdwlan.e18) do copy /y %B%\%%f %D%\%%f >nul || goto :bad_copy
for %%f in (%D%\wlanfw20.mbn) do if not "%%~zf"=="3650000" goto :bad_copy
for %%f in (%D%\m3.bin) do if not "%%~zf"=="266668" goto :bad_copy
for %%f in (%D%\bdwlan.elf) do if not "%%~zf"=="57908" goto :bad_copy
>> %R% echo.
>> %R% echo ==== fwrestore: Huawei package (Windows) Wi-Fi firmware restored ====
echo ==== fwrestore: Huawei package (Windows) Wi-Fi firmware restored ====
goto :eof

:no_backup
echo ==== fwrestore STOP: no backup in %B% ====
goto :eof
:bad_copy
echo ==== fwrestore STOP: copy/size check failed ====
>> %R% echo ==== fwrestore FAILED ====
goto :eof
