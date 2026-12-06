rem Read-only report of the last Windows boot: Bluetooth status + qcwlan log.
reg load HKLM\ESYS W:\Windows\System32\config\SYSTEM
set S=HKLM\ESYS\ControlSet001
reg query "%S%\Enum\ACPI\ELSH0B10" /s
reg query "%S%\Enum\ELISHBT" /s
reg query "%S%\Services\elishbt" /v Start
reg query "%S%\Control\Class\{4d36e972-e325-11ce-bfc1-08002be10318}\0009" /v CountryName
reg query "%S%\Control\Class\{4d36e972-e325-11ce-bfc1-08002be10318}\0009" /v Ch1213_options
reg unload HKLM\ESYS
wevtutil qe "W:\Windows\System32\winevt\Logs\Microsoft-Windows-Kernel-PnP%%4Configuration.evtx" /lf:true /rd:true /c:8 /f:text /q:"*[System[EventID=411]]"
echo ==== qcwlan log text (country / regdomain / scan) ====
for %%f in (W:\Windows\System32\LogFiles\WMI\ElishQcwlan.etl*) do findstr /i "country regdomain reg_domain blank" "%%f"
