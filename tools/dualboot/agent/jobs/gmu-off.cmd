rem Rollback for gmu-try.cmd: remove the firmware file, which is the only thing that
rem makes the PEP attempt the GMU bring-up.  The driver itself stays as it is.
if exist W:\Windows\elish-a650-gmu.bin ren W:\Windows\elish-a650-gmu.bin elish-a650-gmu.off
dir W:\Windows\elish-a650-gmu.*
rem Flush the volumes before the user cuts power (file system caches).
fsutil volume dismount W:
fsutil volume dismount S:
echo step done > con
