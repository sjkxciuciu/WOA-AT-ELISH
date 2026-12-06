rem Read-only, after a Windows boot with usbv1: backlight driver state, the
rem xHCI controller (ACPI\PNP0D10), any USB devices and disks it found, the
rem newest PnP problems, and new minidump headers.
X:\elish\acpiname.exe -table ELUS
reg load HKLM\ESYS W:\Windows\System32\config\SYSTEM
reg query "HKLM\ESYS\ControlSet001\Enum\ACPI\ELSH0B12" /s
reg query "HKLM\ESYS\ControlSet001\Enum\ACPI\PNP0D10" /s /v Driver
reg query "HKLM\ESYS\ControlSet001\Enum\ACPI\PNP0D10" /s /v ConfigFlags
reg query "HKLM\ESYS\ControlSet001\Enum\USB" /s /v DeviceDesc
reg query "HKLM\ESYS\ControlSet001\Enum\USBSTOR" /s /v FriendlyName
reg query "HKLM\ESYS\ControlSet001\Enum\HID" /s /v DeviceDesc
reg unload HKLM\ESYS
wevtutil qe "W:\Windows\System32\winevt\Logs\Microsoft-Windows-Kernel-PnP%%4Configuration.evtx" /lf:true /rd:true /c:8 /f:text /q:"*[System[(EventID=411 or EventID=410)]]"
wevtutil qe "W:\Windows\System32\winevt\Logs\System.evtx" /lf:true /rd:true /c:10 /f:text /q:"*[System[Provider[@Name='USBXHCI' or @Name='USBHUB3' or @Name='Microsoft-Windows-Kernel-PnP']]]"
rem Why a driver did not start: load failures, and what PnP logged for it.
wevtutil qe "W:\Windows\System32\winevt\Logs\System.evtx" /lf:true /rd:true /c:8 /f:text /q:"*[System[(EventID=219 or EventID=7000 or EventID=7026)]]"
findstr /i "elsh0b12 elishbl" W:\Windows\INF\setupapi.dev.log
reg load HKLM\ESOFT W:\Windows\System32\config\SOFTWARE
reg query "HKLM\ESOFT\Microsoft\Windows\CurrentVersion\Setup\PnpLockdownFiles" /s /f elishbl
reg unload HKLM\ESOFT
dir W:\Windows\System32\drivers\wdf*.sys
for %%D in (W:\Windows\Minidump\*.dmp) do X:\elish\acpiname.exe -dump %%D
rem Flush the esp before the user cuts power (FAT cache).
fsutil volume dismount S:
echo step done > con
