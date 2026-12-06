rem gpuv1 test: check that the UEFI patched SOSI (SMEM SoC-info item) in the
rem DSDT; only then stage the qcpep install (same steps as pep-install.cmd).
X:\elish\acpiname.exe > X:\elish\acpi.txt
type X:\elish\acpi.txt
find "DEADBEEF" X:\elish\acpi.txt >nul && (echo SOSI not patched, qcpep not staged & fsutil volume dismount S: & goto :eof)
if not exist X:\elish\kona\pep\qcpep.wd8250.inf (echo no kona pep in this ramdisk & goto :eof)
mkdir W:\elish\kona\pep 2>nul
copy /y X:\elish\kona\pep\* W:\elish\kona\pep\
rem The catalogs are re-signed with elish-test (the WOA signing CA is not in
rem the Windows root store, so pnputil refused them); trust that cert first.
rem qcpep blue-screened the moment pnputil started it, and the registry writes
rem of that boot were lost, so the one-shot service ran again on the next boot.
rem Delete it first and wait 90 s so the hive is flushed before pnputil runs.
> W:\elish\fix.cmd echo sc delete elishfix
>> W:\elish\fix.cmd echo ping -n 90 127.0.0.1
>> W:\elish\fix.cmd echo certutil -addstore -f Root C:\elish\kona\pep\elish-test.cer
>> W:\elish\fix.cmd echo certutil -addstore -f TrustedPublisher C:\elish\kona\pep\elish-test.cer
>> W:\elish\fix.cmd echo pnputil /add-driver C:\elish\kona\pep\qcpep.wd8250.inf /install
>> W:\elish\fix.cmd echo sc query qcpep
type W:\elish\fix.cmd
reg load HKLM\ESYS W:\Windows\System32\config\SYSTEM
set K=HKLM\ESYS\ControlSet001\Services\elishfix
reg add %K% /v Type /t REG_DWORD /d 16 /f
reg add %K% /v Start /t REG_DWORD /d 2 /f
reg add %K% /v ErrorControl /t REG_DWORD /d 0 /f
rem pnputil outlasts the 45 s service start timeout, after which SCM kills the
rem service process: "start" runs fix.cmd as a separate process that survives.
> W:\elish\fixrun.cmd echo call C:\elish\fix.cmd ^> C:\elish\fix.log 2^>^&1
type W:\elish\fixrun.cmd
reg add %K% /v ImagePath /t REG_EXPAND_SZ /d "%%SystemRoot%%\System32\cmd.exe /c start /min C:\elish\fixrun.cmd" /f
reg add %K% /v ObjectName /t REG_SZ /d LocalSystem /f
reg query %K%
rem pep-off left qcpep at Start=4; back to boot start if it is installed.
reg query HKLM\ESYS\ControlSet001\Services\qcpep /v ImagePath && reg add HKLM\ESYS\ControlSet001\Services\qcpep /v Start /t REG_DWORD /d 0 /f
reg unload HKLM\ESYS
echo pep-install staged
rem Flush the esp before the user cuts power (FAT cache).
fsutil volume dismount S:
echo step done > con
