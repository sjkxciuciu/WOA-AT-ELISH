rem qcwlan log: "blank regdomain card, countrycode = 0x0" -> world mode 0x6c,
rem no 5 GHz.  Give the driver the country (Spain) and channels 12/13.
call X:\elish\qclog.cmd
reg load HKLM\ESYS W:\Windows\System32\config\SYSTEM
set K=HKLM\ESYS\ControlSet001\Control\Class\{4d36e972-e325-11ce-bfc1-08002be10318}\0009
reg query "%K%" /v DriverDesc
reg add "%K%" /v CountryName /t REG_SZ /d ES /f
reg add "%K%" /v Ch1213_options /t REG_DWORD /d 1 /f
reg unload HKLM\ESYS
