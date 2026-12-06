rem Remove everything added since Wi-Fi first worked (Bluetooth install,
rem Ch12/13), so SYSTEM is back to that state.  Keeps BCD recovery off.
reg load HKLM\ESYS W:\Windows\System32\config\SYSTEM
set S=HKLM\ESYS\ControlSet001
reg delete "%S%\Enum\ACPI\ELSH0B10" /f
reg delete "%S%\Enum\ELISHBT" /f
reg delete "%S%\Control\Class\{4d36e97d-e325-11ce-bfc1-08002be10318}\9999" /f
reg delete "%S%\Services\elishbt" /f
reg delete "%S%\Services\BthMini\Enum" /f
reg delete "%S%\Control\Class\{4d36e972-e325-11ce-bfc1-08002be10318}\0009" /v Ch1213_options /f
reg delete "%S%\Control\Class\{4d36e972-e325-11ce-bfc1-08002be10318}\0009" /v CountryName /f
reg query HKLM\ESYS\Select
reg unload HKLM\ESYS
del W:\Windows\System32\drivers\elishbt.sys
del W:\Windows\INF\oem98.inf
bcdedit /store S:\EFI\Microsoft\Boot\BCD /set {default} bootlog No
dir /a W:\Windows\System32\config\SYSTEM*
