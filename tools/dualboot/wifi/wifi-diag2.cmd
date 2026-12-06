@echo off
rem elish: one WinPE pass after a Windows boot with touch driver v8 -
rem page 1: the ElishW* SMMU / PCIe snapshot it recorded, page 2: the Wi-Fi
rem device's latest Kernel-PnP 411 (problem status, with its date).
rem Read-only except copies in W:\ElishDrivers.  60 s per page.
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

reg load HKLM\ESYS W:\Windows\System32\config\SYSTEM >nul || goto :bad_reg
reg query "HKLM\ESYS\ControlSet001\Enum\ACPI\NTTS3652\1\Device Parameters" | find "ElishW" > W:\ElishDrivers\wdiag-last.txt
reg unload HKLM\ESYS >nul

set L=W:\Windows\System32\winevt\Logs
set WIFI=PCI\VEN_17CB^&DEV_1101^&SUBSYS_010817CB^&REV_01\4^&354dc085^&0^&0000
wevtutil qe "%L%\Microsoft-Windows-Kernel-PnP%%4Configuration.evtx" /lf:true /rd:true /c:1 /f:text /q:"*[System[EventID=411]] and *[EventData[Data[@Name='DeviceInstanceId']='%WIFI%']]" > W:\ElishDrivers\events-wifi-411.txt 2>&1

rem v163 UEFI: the PC reads S:\elish\result.txt back with "fastboot get_staged".
if not exist S:\elish mkdir S:\elish
> S:\elish\result.txt echo ==== elish wifi diag2 %DATE% %TIME% ====
>> S:\elish\result.txt echo ---- ElishW ----
type W:\ElishDrivers\wdiag-last.txt >> S:\elish\result.txt
>> S:\elish\result.txt echo ---- Wi-Fi Kernel-PnP 411 ----
type W:\ElishDrivers\events-wifi-411.txt >> S:\elish\result.txt

cls
echo ==== PAGE 1/2  ElishW (SMMU / PCIe, last snapshot of the last boot) ====
type W:\ElishDrivers\wdiag-last.txt | find /v "ElishWGfar" | find /v "ElishWRcBus"
echo ==== PAGE 1/2 end, next page in 60 s ====
ping -n 61 127.0.0.1 >nul

cls
echo ==== PAGE 2/2  Wi-Fi Kernel-PnP 411 (newest) ====
type W:\ElishDrivers\events-wifi-411.txt | find /v "Log Name:" | find /v "Task:" | find /v "Level:" | find /v "Opcode:" | find /v "Keyword:" | find /v "User" | find /v "Computer:" | find /v "Class Guid" | find /v "Driver Date" | find /v "Driver Rank" | find /v "Matching Device" | find /v "Outranked"
echo ==== end ====
goto :end

:bad_disk
echo ==== STOP: disk 0 / partition offsets do not match, nothing read ====
goto :end
:bad_win
echo ==== STOP: W: has no Windows ====
goto :end
:bad_reg
echo ==== STOP: could not load the offline SYSTEM hive ====
goto :end
:end
