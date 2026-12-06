rem 2026-11-29 (user asked): remove the two logon tests - the G1 x64 GPU test and the Wi-Fi
rem diagnostics - from the all-users Startup folder, clear their pending flags, and switch
rem qcwlan's debug output and the ElishQcwlan ETW AutoLogger off (they were diagnostics only).
rem The x64 kit itself (C:\elish\vk64, dxvk64, d3d1264) and bdwlan.eff stay: S1 needs the kit.
set SU=W:\ProgramData\Microsoft\Windows\Start Menu\Programs\StartUp
dir "%SU%"
if exist "%SU%\elish-g1-x64.cmd" del /f /q "%SU%\elish-g1-x64.cmd"
if exist "%SU%\elish-wifi-w1.cmd" del /f /q "%SU%\elish-wifi-w1.cmd"
if exist W:\elish\vk64\g1-pending.txt > W:\elish\vk64\g1-pending.txt echo 0
if exist W:\elish\wifi\wifi-pending.txt > W:\elish\wifi\wifi-pending.txt echo 0
dir "%SU%"
reg load HKLM\ESYS W:\Windows\System32\config\SYSTEM
reg add "HKLM\ESYS\ControlSet001\Services\qcwlan\Parameters" /v MPGlobalDebugLevel /t REG_DWORD /d 0 /f
reg add "HKLM\ESYS\ControlSet001\Services\qcwlan\Parameters" /v GlobalDebugLogOutput /t REG_DWORD /d 0 /f
reg add "HKLM\ESYS\ControlSet001\Control\WMI\Autologger\ElishQcwlan" /v Start /t REG_DWORD /d 0 /f
reg query "HKLM\ESYS\ControlSet001\Services\qcwlan\Parameters"
reg query "HKLM\ESYS\ControlSet001\Control\WMI\Autologger\ElishQcwlan" /v Start
reg unload HKLM\ESYS
echo cleanup done
fsutil volume dismount W:
fsutil volume dismount S:
echo step done > con
