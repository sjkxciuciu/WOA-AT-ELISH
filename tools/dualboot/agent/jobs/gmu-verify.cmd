rem Verify which PEP build is actually on the Windows partition, re-copy v0.20 and
rem check the result.  Nothing is flashed; no Windows boot is needed.
set F=W:\Windows\System32\DriverStore\FileRepository\qcpep.wd8250.inf_arm64_5946bbfc6d49db89
echo ==== pep log on the windows partition ====
dir W:\Windows\elish-pep.log
echo ==== crash dumps ====
dir W:\Windows\Minidump
dir W:\Windows\MEMORY.DMP
echo ==== source in the PE image ====
dir X:\elish\pepc\qcpep8250.sys
certutil -hashfile X:\elish\pepc\qcpep8250.sys SHA256
echo ==== driver store before ====
dir %F%\qcpep8250.sys
certutil -hashfile %F%\qcpep8250.sys SHA256
echo ==== system32 drivers before ====
dir W:\Windows\System32\drivers\qcpep8250.sys
certutil -hashfile W:\Windows\System32\drivers\qcpep8250.sys SHA256
echo ==== copy ====
attrib -r -s -h %F%\qcpep8250.sys
copy /y X:\elish\pepc\qcpep8250.sys %F%\qcpep8250.sys
echo copy store rc %ERRORLEVEL%
if exist W:\Windows\System32\drivers\qcpep8250.sys (
  attrib -r -s -h W:\Windows\System32\drivers\qcpep8250.sys
  copy /y X:\elish\pepc\qcpep8250.sys W:\Windows\System32\drivers\qcpep8250.sys
  echo copy drivers rc %ERRORLEVEL%
)
echo ==== driver store after ====
certutil -hashfile %F%\qcpep8250.sys SHA256
echo ==== system32 drivers after ====
certutil -hashfile W:\Windows\System32\drivers\qcpep8250.sys SHA256
echo ==== firmware ====
dir W:\Windows\elish-a650-gmu.bin
echo ==== qcpep service start ====
reg load HKLM\ESYS W:\Windows\System32\config\SYSTEM
reg add HKLM\ESYS\ControlSet001\Services\qcpep /v Start /t REG_DWORD /d 0 /f
reg query HKLM\ESYS\ControlSet001\Services\qcpep /v Start
reg query HKLM\ESYS\ControlSet001\Services\qcpep /v ImagePath
reg unload HKLM\ESYS
echo gmu verify done
fsutil volume dismount W:
fsutil volume dismount S:
echo step done > con
