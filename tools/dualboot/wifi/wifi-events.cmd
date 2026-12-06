@echo off
rem elish: show why qcwlan stops with Code 10, from the installed Windows'
rem own event logs (read offline with wevtutil).  Read-only except for the
rem copies written to W:\ElishDrivers\events-*.txt.  Three short pages, 60 s
rem each, so every page fits on screen without scrolling (no keyboard).
cd /d X:\elish
set ESP_OFF=145549688832
set WIN_OFF=146086559744

rawdisk find 61880320 > X:\elish\find.txt
find "PhysicalDrive0: 4096-byte sectors, 61880320 LBAs  <== match" X:\elish\find.txt >nul || goto :bad_disk
diskpart /s X:\elish\dp-check.txt > X:\elish\dp-check.log
find "%ESP_OFF%" X:\elish\dp-check.log >nul || goto :bad_disk
find "%WIN_OFF%" X:\elish\dp-check.log >nul || goto :bad_disk
diskpart /s X:\elish\dp-letters.txt > X:\elish\dp-letters.log
if not exist W:\Windows\System32\ntoskrnl.exe goto :bad_win
if not exist W:\ElishDrivers mkdir W:\ElishDrivers

set L=W:\Windows\System32\winevt\Logs
set PNP=%L%\Microsoft-Windows-Kernel-PnP%%4Configuration.evtx
rem Wi-Fi endpoint instance (seen in Enum\PCI on this install).
set WIFI=PCI\VEN_17CB^&DEV_1101^&SUBSYS_010817CB^&REV_01\4^&354dc085^&0^&0000

rem Page 1: Kernel-PnP 411 for the Wi-Fi device only (problem + status).
wevtutil qe "%PNP%" /lf:true /rd:true /c:2 /f:text /q:"*[System[EventID=411]] and *[EventData[Data[@Name='DeviceInstanceId']='%WIFI%']]" > W:\ElishDrivers\events-wifi-411.txt 2>&1
rem Page 2: qcwlan's own events.
wevtutil qe "%L%\System.evtx" /lf:true /rd:true /c:4 /f:text /q:"*[System[Provider[@Name='qcwlan']]]" > W:\ElishDrivers\events-qcwlan.txt 2>&1
rem Page 3: NDIS events.
wevtutil qe "%L%\System.evtx" /lf:true /rd:true /c:4 /f:text /q:"*[System[Provider[@Name='NDIS' or @Name='Microsoft-Windows-NDIS']]]" > W:\ElishDrivers\events-ndis.txt 2>&1

rem Page 4 (fallback if the instance ID above is off): the newest 10
rem problem events of any device, device lines then status lines, same order.
wevtutil qe "%PNP%" /lf:true /rd:true /c:10 /f:text /q:"*[System[EventID=411]]" > W:\ElishDrivers\events-411-all.txt 2>&1
type W:\ElishDrivers\events-411-all.txt | find "\" | find /v "Log Name" > X:\elish\p4.txt
echo ---- status, same order ---- >> X:\elish\p4.txt
type W:\ElishDrivers\events-411-all.txt | find "0xC" >> X:\elish\p4.txt

call :page 1 "Kernel-PnP 411 for the Wi-Fi device" W:\ElishDrivers\events-wifi-411.txt
call :page 2 "qcwlan events" W:\ElishDrivers\events-qcwlan.txt
call :page 3 "NDIS events" W:\ElishDrivers\events-ndis.txt
call :page 4 "newest 10 device problems (devices, then status)" X:\elish\p4.txt
echo ==== end: pages also saved to W:\ElishDrivers\events-*.txt ====
goto :end

:page
cls
echo ==== PAGE %1/4  %~2 ====
type %3 | find /v "Log Name:" | find /v "Date:" | find /v "Task:" | find /v "Level:" | find /v "Opcode:" | find /v "Keyword:" | find /v "User" | find /v "Computer:" | find /v "Class Guid" | find /v "Driver Date" | find /v "Driver Rank" | find /v "Matching Device" | find /v "Outranked"
echo ==== PAGE %1/4 end, next page in 60 s ====
ping -n 61 127.0.0.1 >nul
goto :eof

:bad_disk
echo ==== STOP: disk 0 / partition offsets do not match, nothing read ====
goto :end
:bad_win
echo ==== STOP: W: has no Windows ====
goto :end
:end
