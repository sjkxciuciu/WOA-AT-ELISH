rem D1b revert (2026-11-20): give the screen back to the Microsoft Basic Display Adapter.
rem Offline, from WinPE: elishrgpu DisplayEnable = 0 (render only again at the next boot) and
rem GPU0 (ACPI\VEN_QCOM&DEV_253A&SUBSYS_MTP08250&REV_0510\0) ConfigFlags = 0 (enabled, as before
rem D1b).  Nothing else changes; nothing is deleted.  Runner: run-d1b-off.ps1 [-FromFb].
reg load HKLM\ESYS W:\Windows\System32\config\SYSTEM
set "GPU0=HKLM\ESYS\ControlSet001\Enum\ACPI\VEN_QCOM&DEV_253A&SUBSYS_MTP08250&REV_0510\0"
echo before:
reg query HKLM\ESYS\ControlSet001\Services\elishrgpu\Parameters
reg query "%GPU0%" /v ConfigFlags
reg add HKLM\ESYS\ControlSet001\Services\elishrgpu\Parameters /v DisplayEnable /t REG_DWORD /d 0 /f
reg add HKLM\ESYS\ControlSet001\Services\elishrgpu\Parameters /v UmdAllow /t REG_SZ /d "" /f
reg query "%GPU0%" > nul 2>&1 && reg add "%GPU0%" /v ConfigFlags /t REG_DWORD /d 0 /f
echo after:
reg query HKLM\ESYS\ControlSet001\Services\elishrgpu\Parameters
reg query "%GPU0%" /v ConfigFlags
reg unload HKLM\ESYS
rem keep the D1b run's KMD logs for the next log cycle
if exist W:\Windows\elish-gpu-kmd.log copy /y W:\Windows\elish-gpu-kmd.log W:\elish\kmd-d1b.log
if exist W:\Windows\elish-gpu-kmd-b.log copy /y W:\Windows\elish-gpu-kmd-b.log W:\elish\kmd-d1b-b.log
echo D1B REVERTED
fsutil volume dismount W:
echo step done > con
