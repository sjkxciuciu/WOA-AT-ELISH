@echo off
rem elish: capture qcwlan's own debug log (ETW) across one Windows boot.
rem Each run: if the previous Windows boot left an .etl, hand it to the esp
rem (S:\elish\result.txt, read back with v166+ "fastboot get_staged");
rem otherwise put a report there on why there is none.  Then (re)arm the
rem driver's debug output and the ETW AutoLogger for the next boot.
rem Writes: Windows SYSTEM hive (Services\qcwlan\Parameters,
rem Control\WMI\Autologger\ElishQcwlan), W:\ElishDrivers, S:\elish.
cd /d X:\elish
set ESP_OFF=145549688832
set WIN_OFF=146086559744
set R=S:\elish\result.txt
rem v2: default ETW directory; the v1 path C:\ElishDrivers produced nothing.
set ETL=W:\Windows\System32\LogFiles\WMI\ElishQcwlan.etl
set ETL1=W:\ElishDrivers\qcwlan.etl

rawdisk find 61880320 > X:\elish\find.txt
find "PhysicalDrive0: 4096-byte sectors, 61880320 LBAs  <== match" X:\elish\find.txt >nul || goto :bad_disk
diskpart /s X:\elish\dp-check.txt > X:\elish\dp-check.log
find "%ESP_OFF%" X:\elish\dp-check.log >nul || goto :bad_disk
find "%WIN_OFF%" X:\elish\dp-check.log >nul || goto :bad_disk
diskpart /s X:\elish\dp-letters.txt > X:\elish\dp-letters.log
if not exist W:\Windows\System32\ntoskrnl.exe goto :bad_win
if not exist W:\ElishDrivers mkdir W:\ElishDrivers
if not exist S:\elish mkdir S:\elish

rem v3: the AutoLogger has FileCounter, so the files are named *.etl.001 etc.
rem Concatenate every one found (binary) into result.txt and archive them.
set FOUND=
if not exist W:\ElishDrivers\etl-archive mkdir W:\ElishDrivers\etl-archive
if exist %R% del %R%
for %%f in (W:\ElishDrivers\qcwlan.etl* W:\Windows\System32\LogFiles\WMI\ElishQcwlan.etl*) do (
  set FOUND=1
  >> %R% echo ==== ETL %%~nxf %%~zf bytes ====
  copy /b %R% + "%%f" %R%.tmp >nul && move /y %R%.tmp %R% >nul
  move /y "%%f" W:\ElishDrivers\etl-archive\ >nul
)
if defined FOUND (
  echo ==== previous .etl files copied to the esp for fastboot get_staged ====
) else (
  call :report
  echo ==== no .etl from the last boot; report written to the esp ====
)

reg load HKLM\ESYS W:\Windows\System32\config\SYSTEM >nul || goto :bad_reg
set S=HKLM\ESYS\ControlSet001
reg add "%S%\Services\qcwlan\Parameters" /v MPGlobalDebugLevel /t REG_DWORD /d 7 /f >nul
reg add "%S%\Services\qcwlan\Parameters" /v MPGlobalDebugComponents /t REG_DWORD /d 0xffffffff /f >nul
reg add "%S%\Services\qcwlan\Parameters" /v GlobalDebugLogOutput /t REG_DWORD /d 1 /f >nul
set A=%S%\Control\WMI\Autologger\ElishQcwlan
reg add "%A%" /v Start /t REG_DWORD /d 1 /f >nul
reg add "%A%" /v Guid /t REG_SZ /d {7d1e0e4a-5b8f-4c51-9f6e-e1157a6c0d01} /f >nul
reg add "%A%" /v FileName /t REG_SZ /d "%%SystemRoot%%\System32\LogFiles\WMI\ElishQcwlan.etl" /f >nul
reg add "%A%" /v FileMax /t REG_DWORD /d 24 /f >nul
reg add "%A%" /v BufferSize /t REG_DWORD /d 64 /f >nul
reg add "%A%" /v MinimumBuffers /t REG_DWORD /d 16 /f >nul
reg add "%A%" /v MaximumBuffers /t REG_DWORD /d 64 /f >nul
reg add "%A%" /v FlushTimer /t REG_DWORD /d 1 /f >nul
reg delete "%A%" /v LogFileMode /f >nul 2>&1
reg delete "%A%" /v Status /f >nul 2>&1
for %%g in ({bb6f5b93-635c-47be-816f-e895e77064a8} {9edeb0ab-991a-4ed4-9672-8d5f3d3adf8b}) do (
  reg add "%A%\%%g" /v Enabled /t REG_DWORD /d 1 /f >nul
  reg add "%A%\%%g" /v EnableLevel /t REG_DWORD /d 0xff /f >nul
  reg add "%A%\%%g" /v MatchAnyKeyword /t REG_QWORD /d 0xffffffffffffffff /f >nul
)
reg unload HKLM\ESYS >nul
for %%f in (%R%) do echo ==== qclog done: result.txt %%~zf bytes.  Hold power to go back to Android. ====
goto :end

:report
> %R% echo ==== qclog report: no .etl after the last Windows boot ====
>> %R% echo ---- W:\ElishDrivers ----
dir W:\ElishDrivers >> %R% 2>&1
>> %R% echo ---- LogFiles\WMI (*.etl) ----
dir /o-d W:\Windows\System32\LogFiles\WMI\*.etl >> %R% 2>&1
reg load HKLM\ESYS W:\Windows\System32\config\SYSTEM >nul 2>&1
>> %R% echo ---- Autologger\ElishQcwlan ----
reg query "HKLM\ESYS\ControlSet001\Control\WMI\Autologger\ElishQcwlan" /s >> %R% 2>&1
>> %R% echo ---- Services\qcwlan\Parameters ----
reg query "HKLM\ESYS\ControlSet001\Services\qcwlan\Parameters" >> %R% 2>&1
reg unload HKLM\ESYS >nul 2>&1
>> %R% echo ---- Kernel-EventTracing/Admin (newest 15) ----
wevtutil qe "W:\Windows\System32\winevt\Logs\Microsoft-Windows-Kernel-EventTracing%%4Admin.evtx" /lf:true /rd:true /c:15 /f:text >> %R% 2>&1
>> %R% echo ---- System: Kernel-EventTracing / qcwlan (newest 10) ----
wevtutil qe "W:\Windows\System32\winevt\Logs\System.evtx" /lf:true /rd:true /c:10 /f:text /q:"*[System[Provider[@Name='Microsoft-Windows-Kernel-EventTracing' or @Name='qcwlan']]]" >> %R% 2>&1
goto :eof

:bad_disk
echo ==== STOP: disk 0 / partition offsets do not match, nothing written ====
goto :end
:bad_win
echo ==== STOP: W: has no Windows ====
goto :end
:bad_reg
echo ==== STOP: could not load the offline SYSTEM hive ====
goto :end
:end
