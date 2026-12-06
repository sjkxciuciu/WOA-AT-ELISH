rem Read-only: is the inbox bth.inf package in the driver store?
echo step 1 > con
dir /ad /b W:\Windows\System32\DriverStore\FileRepository\bth*
echo ---- contents ----
for /d %%d in (W:\Windows\System32\DriverStore\FileRepository\bth.inf_*) do dir /s "%%d"
echo ---- DRIVERS hive: bth.inf entries ----
reg load HKLM\EDRV W:\Windows\System32\config\DRIVERS
reg query "HKLM\EDRV\DriverDatabase\DriverInfFiles\bth.inf"
reg query "HKLM\EDRV\DriverDatabase\DeviceIds\MS_BTHX_BTHMINI"
reg unload HKLM\EDRV
echo step 2 done > con
