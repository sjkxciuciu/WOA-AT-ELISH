rem Read-only: nt36xxx diagnostics of the last Windows boot (Elish* values),
rem the touch driver binding and the HID child devices.
reg load HKLM\ESYS W:\Windows\System32\config\SYSTEM
reg query "HKLM\ESYS\ControlSet001\Enum\ACPI\NTTS3652\1"
reg query "HKLM\ESYS\ControlSet001\Enum\ACPI\NTTS3652\1\Device Parameters"
reg query "HKLM\ESYS\ControlSet001\Enum\HID" /s /f NTTS3652 /k
reg query "HKLM\ESYS\ControlSet001\Services\nt36xxx"
reg unload HKLM\ESYS
dir W:\Windows\System32\drivers\nt36xxx.sys W:\Windows\System32\drivers\novatek_ts_fw.bin
rem Flush the esp before the user cuts power (FAT cache).
fsutil volume dismount S:
echo step done > con
