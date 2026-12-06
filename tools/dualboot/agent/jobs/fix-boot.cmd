rem Undo what may block Windows boot: elishbt off, Huawei Wi-Fi package back,
rem plus the last boot's report and System log errors.
call X:\elish\qclog.cmd
call X:\elish\bt-install.cmd
reg load HKLM\ESYS W:\Windows\System32\config\SYSTEM >nul
reg query HKLM\ESYS\ControlSet001\Services\elishbt /v Start
reg query HKLM\ESYS\ControlSet001\Control\Class\{4d36e972-e325-11ce-bfc1-08002be10318}\0009 /v CountryName
reg unload HKLM\ESYS >nul
dir W:\Windows\System32\drivers\bdwlan.elf W:\Windows\System32\drivers\wlanfw20.mbn
