rem Put PEP v0.13 in place and give it the GMU firmware, so that about 2 minutes after
rem the next Windows boot it tries once to bring the Adreno 650 GMU up.  Every step is in
rem W:\Windows\elish-pep.log, which the PEP rewrites every 2 seconds.
rem Undo: jobs\gmu-off.cmd removes the firmware file, which is what enables the attempt.
set F=W:\Windows\System32\DriverStore\FileRepository\qcpep.wd8250.inf_arm64_5946bbfc6d49db89
if not exist %F%\qcpep8250.sys (echo driver store path missing & goto :end)
if not exist X:\elish\pepc\a650_gmu.bin (echo no gmu firmware in the PE image & goto :end)
copy /y X:\elish\pepc\qcpep8250.sys %F%\qcpep8250.sys
dir %F%\qcpep8250.sys
copy /y X:\elish\pepc\a650_gmu.bin W:\Windows\elish-a650-gmu.bin
dir W:\Windows\elish-a650-gmu.bin
rem v0.34: the SQE (CP microcode) for the first command.
if exist X:\elish\pepc\a650_sqe.fw copy /y X:\elish\pepc\a650_sqe.fw W:\Windows\elish-a650-sqe.fw
dir W:\Windows\elish-a650-sqe.fw
if exist X:\elish\pepc\a650_zap.elf copy /y X:\elish\pepc\a650_zap.elf W:\Windows\elish-a650-zap.elf
dir W:\Windows\elish-a650-zap.elf
reg load HKLM\ESYS W:\Windows\System32\config\SYSTEM
reg add HKLM\ESYS\ControlSet001\Services\qcpep /v Start /t REG_DWORD /d 0 /f
reg query HKLM\ESYS\ControlSet001\Services\qcpep /v Start
reg unload HKLM\ESYS
echo gmu try staged
:end
rem Flush the volumes before the user cuts power (file system caches).
fsutil volume dismount W:
fsutil volume dismount S:
echo step done > con
