rem Read-only: which drivers the GPU depends on are installed on the Windows partition.
reg load HKLM\ESYS W:\Windows\System32\config\SYSTEM
for %%S in (qcsmmu qcpil qcscm qctree qcrpen qcpmic QCDX qcpep) do reg query "HKLM\ESYS\ControlSet001\Services\%%S" /v Start
reg query "HKLM\ESYS\ControlSet001\Services" /f qc /k
reg query "HKLM\ESYS\ControlSet001\Enum\ACPI" /s /f "QCOM253A" /k
reg query "HKLM\ESYS\ControlSet001\Enum\ACPI" /k
reg unload HKLM\ESYS
dir /b W:\Windows\System32\DriverStore\FileRepository | findstr /i "qc"
dir W:\Windows\System32\drivers\qc*.sys
rem Flush the volumes before the user cuts power (file system caches).
fsutil volume dismount W:
fsutil volume dismount S:
echo step done > con
