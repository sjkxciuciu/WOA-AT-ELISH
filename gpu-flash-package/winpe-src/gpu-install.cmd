@echo off
rem elish GPU package (WinPE side), for a Windows NOT installed by the one-click package
rem (the friend's 512 GB elish) as well as one-click installs.  Boots with the fgpu UEFI
rem (friend's UEFI + gpuv21 ACPI: PEP0 / GPU0 present).  Mode from the PC
rem ("fastboot getvar arg:M=<mode>"):
rem   M=gpu     install / update the GPU stack, screen on the Adreno after the 2nd boot
rem   M=render  install / update, screen stays on Microsoft Basic Display (GPU renders only)
rem   M=off     switch the GPU driver off (elishrgpu Start=4, Basic Display back on GPU0)
rem   M=log     only collect logs, change nothing
rem Before any change: SYSTEM / SOFTWARE hives and BCD are copied to W:\elish\gpu-backup\<n>.
rem Result: esp \elish\result.txt (the PC reads it with "fastboot get_staged").
setlocal enabledelayedexpansion
cd /d X:\elish
set ARG_M=gpu
elisharg X:\elish\arg.cmd >nul 2>&1 && call X:\elish\arg.cmd
set G=X:\elish\gpu
echo ==== elish GPU package, mode %ARG_M% ====
if /i not "%ARG_M%"=="gpu" if /i not "%ARG_M%"=="render" if /i not "%ARG_M%"=="off" if /i not "%ARG_M%"=="log" (echo ==== STOP: unknown mode %ARG_M% ==== & goto :end)

rem ---------------- find the esp (S:) and the Windows partition (W:) ----------------
diskpart /s X:\elish\dp-rescan.txt > nul
set ESP_NUM=
set WIN_NUM=
set FOUND_BY=
rem 1) one-click layout: gptsplit finds esp / win by name (plan never writes)
gptsplit plan auto 32 X:\elish\gpt.cmd > X:\elish\gpt.log 2>&1
call X:\elish\gpt.cmd 2>nul
if defined ESP_NUM if defined WIN_NUM (
  call :assign !WIN_NUM! W
  call :assign !ESP_NUM! S
  if exist W:\Windows\System32\config\SYSTEM if exist S:\EFI\Microsoft\Boot\BCD set FOUND_BY=name
)
rem 2) any other layout: test every partition of disk 0 (numbers only, language-independent)
if not defined FOUND_BY call :scan
if not defined FOUND_BY goto :no_part
echo [disk] esp = partition %ESP_NUM%, win = partition %WIN_NUM% (found by %FOUND_BY%)
mkdir S:\elish 2>nul
set R=S:\elish\result.txt
> %R% echo ===== elish GPU package %DATE% %TIME% mode %ARG_M% =====
>> %R% echo esp = partition %ESP_NUM%, win = partition %WIN_NUM% (found by %FOUND_BY%)
type X:\elish\scan.log >> %R% 2>nul

rem ---------------- what is there now ----------------
reg load HKLM\ESOFT W:\Windows\System32\config\SOFTWARE >> %R% 2>&1
>> %R% echo ===== Windows build
reg query "HKLM\ESOFT\Microsoft\Windows NT\CurrentVersion" /v CurrentBuild >> %R% 2>&1
reg query "HKLM\ESOFT\Microsoft\Windows NT\CurrentVersion" /v UBR >> %R% 2>&1
reg query "HKLM\ESOFT\Microsoft\Windows NT\CurrentVersion" /v ProductName >> %R% 2>&1
reg unload HKLM\ESOFT >> %R% 2>&1
>> %R% echo ===== driver store (qcpep / elishrgpu / Qualcomm GPU, SMMU)
dir /b /ad W:\Windows\System32\DriverStore\FileRepository\qcpep* W:\Windows\System32\DriverStore\FileRepository\elishrgpu* W:\Windows\System32\DriverStore\FileRepository\qcdx* W:\Windows\System32\DriverStore\FileRepository\qcsmmu* >> %R% 2>&1
>> %R% echo ===== logs of the last boots
for %%F in (W:\elish\gpu-firstboot.log W:\elish\gpu-firstboot-prev.log) do if exist %%F (echo ---- %%F >> %R% & type %%F >> %R%)
if exist W:\Windows\elish-pep.log (echo ---- elish-pep.log >> %R% & dir W:\Windows\elish-pep.log >> %R% & type W:\Windows\elish-pep.log >> %R%)
if exist W:\Windows\elish-gpu-kmd.log (echo ---- elish-gpu-kmd.log >> %R% & dir W:\Windows\elish-gpu-kmd.log >> %R% & type W:\Windows\elish-gpu-kmd.log >> %R%)
if exist W:\Users\Public\elish-display.log (echo ---- elish-display.log >> %R% & type W:\Users\Public\elish-display.log >> %R%)
>> %R% echo ===== crash / unexpected shutdown events
wevtutil qe W:\Windows\System32\winevt\Logs\System.evtx /lf:true /c:10 /rd:true /f:text /q:"*[System[(EventID=41 or EventID=1001 or EventID=6008)]]" >> %R% 2>&1
dir W:\Windows\Minidump >> %R% 2>&1
>> %R% echo ===== boot configuration
bcdedit /store S:\EFI\Microsoft\Boot\BCD /enum {default} >> %R% 2>&1
reg load HKLM\ESYS W:\Windows\System32\config\SYSTEM >> %R% 2>&1
set S=HKLM\ESYS\ControlSet001
>> %R% echo ===== services before
for %%V in (qcpep elishrgpu elishgpufix) do reg query "%S%\Services\%%V" >> %R% 2>&1
reg query "%S%\Services\elishrgpu\Parameters" >> %R% 2>&1
reg query "%S%\Enum\ACPI\VEN_QCOM&DEV_253A&SUBSYS_MTP08250&REV_0510\0" /v ConfigFlags >> %R% 2>&1
if /i "%ARG_M%"=="log" (reg unload HKLM\ESYS >> %R% 2>&1 & echo ==== LOG DONE: logs saved, nothing changed ==== & goto :done)

rem ---------------- backup (never overwritten: next free number) ----------------
reg unload HKLM\ESYS >> %R% 2>&1
set BN=0
:bk_next
set /a BN+=1
if exist W:\elish\gpu-backup\%BN% goto bk_next
set BK=W:\elish\gpu-backup\%BN%
mkdir %BK%
copy /y W:\Windows\System32\config\SYSTEM %BK%\SYSTEM >> %R% 2>&1 || goto :bk_fail
copy /y W:\Windows\System32\config\SOFTWARE %BK%\SOFTWARE >> %R% 2>&1 || goto :bk_fail
copy /y S:\EFI\Microsoft\Boot\BCD %BK%\BCD >> %R% 2>&1 || goto :bk_fail
>> %R% echo backup: %BK% (SYSTEM, SOFTWARE, BCD)
reg load HKLM\ESYS W:\Windows\System32\config\SYSTEM >> %R% 2>&1 || goto :hive_fail
if /i "%ARG_M%"=="off" goto :mode_off

rem ---------------- boot: test-signed drivers ----------------
>> %R% echo ===== changes
bcdedit /store S:\EFI\Microsoft\Boot\BCD /set {default} testsigning on >> %R% 2>&1
rem ---------------- PEP (v0.36) ----------------
set "IP="
for /f "tokens=1,2,*" %%A in ('reg query "%S%\Services\qcpep" /v ImagePath 2^>nul') do if /i "%%A"=="ImagePath" set "IP=%%C"
if defined IP (
  set "P=!IP:\SystemRoot\=W:\Windows\!"
  if /i "!P:~0,9!"=="System32\" set "P=W:\Windows\!P!"
  if /i "!P:~0,7!"=="\??\C:\" set "P=W:\!P:~7!"
  >> %R% echo PEP: existing service, ImagePath !IP! -^> !P!
  if exist "!P!" copy /y "!P!" %BK%\qcpep8250-prev.sys >> %R% 2>&1
  copy /y %G%\pep\qcpep8250.sys "!P!" >> %R% 2>&1 || goto :copy_fail
  reg add "%S%\Services\qcpep" /v Start /t REG_DWORD /d 0 /f >> %R% 2>&1
) else (
  >> %R% echo PEP: fresh install ^(service qcpep, ACPI\QCOM2519\2^&daba3ff^&0^)
  copy /y %G%\pep\qcpep8250.sys W:\Windows\System32\drivers\qcpep8250.sys >> %R% 2>&1 || goto :copy_fail
  copy /y %G%\pep\elishpep.inf W:\Windows\INF\oem96.inf >> %R% 2>&1
  call :pep_fresh
)
copy /y %G%\fw\a650_gmu.bin W:\Windows\elish-a650-gmu.bin >> %R% 2>&1 || goto :copy_fail
copy /y %G%\fw\a650_sqe.fw W:\Windows\elish-a650-sqe.fw >> %R% 2>&1 || goto :copy_fail
copy /y %G%\fw\a650_zap.elf W:\Windows\elish-a650-zap.elf >> %R% 2>&1 || goto :copy_fail

rem ---------------- files: KMD package, UMD, Vulkan, DXVK, vkd3d ----------------
for %%D in (W:\elish W:\elish\gpu W:\elish\gpu\kmd W:\elish\umd W:\elish\vk W:\elish\vk64 W:\elish\dxvk W:\elish\dxvk64 W:\elish\d3d12 W:\elish\d3d1264 W:\elish\dxvk-log W:\elish\dxvk-log64) do if not exist %%D mkdir %%D
xcopy /y /q %G%\kmd\* W:\elish\gpu\kmd\ >> %R% 2>&1 || goto :copy_fail
copy /y %G%\devcon.exe W:\elish\gpu\devcon.exe >> %R% 2>&1 || goto :copy_fail
copy /y %G%\gpufix.ps1 W:\elish\gpu\gpufix.ps1 >> %R% 2>&1 || goto :copy_fail
xcopy /y /q %G%\umd\* W:\elish\umd\ >> %R% 2>&1 || goto :copy_fail
xcopy /y /q %G%\vk\* W:\elish\vk\ >> %R% 2>&1 || goto :copy_fail
xcopy /y /q %G%\g1\vk64\* W:\elish\vk64\ >> %R% 2>&1
xcopy /y /q %G%\g1\dxvk64\* W:\elish\dxvk64\ >> %R% 2>&1
xcopy /y /q %G%\g1\d3d1264\* W:\elish\d3d1264\ >> %R% 2>&1
xcopy /y /q %G%\dxvk\* W:\elish\dxvk\ >> %R% 2>&1
xcopy /y /q %G%\d3d12\* W:\elish\d3d12\ >> %R% 2>&1
rem System32: UMD (ARM64X forwarder + both targets), Vulkan loader; other copies kept once in the backup
for %%U in (elishumd.dll elishumd_arm64.dll elishumd_x64.dll) do copy /y %G%\umd\%%U W:\Windows\System32\%%U >> %R% 2>&1
for %%U in (vulkan-1.dll vulkaninfo.exe) do (
  if exist W:\Windows\System32\%%U if not exist %BK%\%%U copy /y W:\Windows\System32\%%U %BK%\%%U >> %R% 2>&1
  copy /y %G%\vk\%%U W:\Windows\System32\%%U >> %R% 2>&1
)
reg load HKLM\ESOFT W:\Windows\System32\config\SOFTWARE >> %R% 2>&1
reg add "HKLM\ESOFT\Khronos\Vulkan\Drivers" /v "C:\elish\vk\elish_icd.json" /t REG_DWORD /d 0 /f >> %R% 2>&1
if exist W:\elish\vk64\elish_icd_x64.json reg add "HKLM\ESOFT\Khronos\Vulkan\Drivers" /v "C:\elish\vk64\elish_icd_x64.json" /t REG_DWORD /d 0 /f >> %R% 2>&1
reg query "HKLM\ESOFT\Khronos\Vulkan\Drivers" >> %R% 2>&1
reg unload HKLM\ESOFT >> %R% 2>&1

rem ---------------- KMD ----------------
set UMDALLOW=dwm.exe;dxgiadaptercache.exe;SystemSettings.exe;Taskmgr.exe
reg add "%S%\Services\elishrgpu\Parameters" /v UmdAllow /t REG_SZ /d "%UMDALLOW%" /f >> %R% 2>&1
set KMD_OLD=
for /d %%D in (W:\Windows\System32\DriverStore\FileRepository\elishrgpu.inf_arm64_*) do (
  set KMD_OLD=1
  if not exist %BK%\elishrgpu-prev.sys copy /y %%D\elishrgpu.sys %BK%\elishrgpu-prev.sys >> %R% 2>&1
  copy /y %G%\kmd\elishrgpu.sys %%D\elishrgpu.sys >> %R% 2>&1
  for %%U in (elishumd.dll elishumd_arm64.dll elishumd_x64.dll) do copy /y %G%\umd\%%U %%D\%%U >> %R% 2>&1
)
reg query "%S%\Services\elishrgpu" /v ImagePath > nul 2>&1 || set KMD_OLD=
if defined KMD_OLD (
  >> %R% echo KMD: already installed, files updated, final settings written now
  reg add "%S%\Services\elishrgpu" /v Start /t REG_DWORD /d 3 /f >> %R% 2>&1
  call :final_%ARG_M%
  > W:\elish\gpu\state.txt echo done
) else (
  >> %R% echo KMD: fresh, installed by the one-shot elishgpufix on the next boot
  rem first boot: render only (Basic Display keeps the screen while the driver is installed)
  reg add "%S%\Services\elishrgpu\Parameters" /v DisplayEnable /t REG_DWORD /d 0 /f >> %R% 2>&1
  > W:\elish\gpu\state.txt echo install
)
> W:\elish\gpu\mode.txt echo %ARG_M%
call :arm_oneshot
goto :report

:mode_off
>> %R% echo ===== changes (off)
reg query "%S%\Services\elishrgpu" /v ImagePath > nul 2>&1 && reg add "%S%\Services\elishrgpu" /v Start /t REG_DWORD /d 4 /f >> %R% 2>&1
call :final_render
if exist W:\elish\gpu\state.txt > W:\elish\gpu\state.txt echo off
>> %R% echo GPU driver off (elishrgpu Start=4); the PEP stays (it only runs where the UEFI has PEP0)
goto :report

:report
>> %R% echo ===== after
for %%V in (qcpep elishrgpu elishgpufix) do reg query "%S%\Services\%%V" >> %R% 2>&1
reg query "%S%\Services\elishrgpu\Parameters" >> %R% 2>&1
reg query "%S%\Enum\ACPI\VEN_QCOM&DEV_253A&SUBSYS_MTP08250&REV_0510\0" /v ConfigFlags >> %R% 2>&1
reg query "%S%\Enum\ACPI\QCOM2519" /s >> %R% 2>&1
reg unload HKLM\ESYS >> %R% 2>&1
bcdedit /store S:\EFI\Microsoft\Boot\BCD /enum {default} >> %R% 2>&1
dir W:\Windows\System32\elishumd*.dll W:\Windows\System32\vulkan-1.dll W:\Windows\elish-a650-* >> %R% 2>&1
certutil -hashfile %G%\pep\qcpep8250.sys SHA256 >> %R% 2>&1
echo ==== GPU %ARG_M% DONE ====
goto :done

rem ================= subroutines =================
:assign
rem %1 = partition number, %2 = letter
(echo select disk 0& echo select partition %1& echo remove letter=%2 noerr& echo assign letter=%2 noerr) > X:\elish\dp-a.txt
diskpart /s X:\elish\dp-a.txt > nul 2>&1
exit /b 0

:unassign
(echo select disk 0& echo select partition %1& echo remove letter=%2 noerr) > X:\elish\dp-a.txt
diskpart /s X:\elish\dp-a.txt > nul 2>&1
exit /b 0

:scan
echo [disk] partition names not found, testing every partition (1-3 minutes)...
rem free W: / S: if the name lookup put them on the wrong partitions
if defined WIN_NUM call :unassign %WIN_NUM% W
if defined ESP_NUM call :unassign %ESP_NUM% S
set ESP_NUM=
set WIN_NUM=
(echo select disk 0& echo list partition) > X:\elish\dp-l.txt
diskpart /s X:\elish\dp-l.txt > X:\elish\dp-l.log 2>&1
> X:\elish\scan.log echo ---- partition scan
set NE=0
set NW=0
for /f "tokens=2" %%N in (X:\elish\dp-l.log) do (
  set /a T=%%N 2>nul
  if "!T!"=="%%N" if %%N gtr 0 (
    call :assign %%N T
    if exist T:\EFI\Microsoft\Boot\BCD (set ESP_NUM=%%N& set /a NE+=1& >> X:\elish\scan.log echo partition %%N: esp ^(BCD^))
    if exist T:\Windows\System32\config\SYSTEM (set WIN_NUM=%%N& set /a NW+=1& >> X:\elish\scan.log echo partition %%N: Windows)
    call :unassign %%N T
  )
)
>> X:\elish\scan.log echo esp candidates !NE!, Windows candidates !NW!
type X:\elish\scan.log
if not "!NE!"=="1" exit /b 1
if not "!NW!"=="1" exit /b 1
call :assign !WIN_NUM! W
call :assign !ESP_NUM! S
if exist W:\Windows\System32\config\SYSTEM if exist S:\EFI\Microsoft\Boot\BCD set FOUND_BY=scan
exit /b 0

:pep_fresh
set SYSCLASS={4d36e97d-e325-11ce-bfc1-08002be10318}
set CN=
for %%N in (9997 9996 9995 9994 9993) do if not defined CN (
  reg query "%S%\Control\Class\%SYSCLASS%\%%N" > nul 2>&1 || set CN=%%N
)
set C=%S%\Control\Class\%SYSCLASS%\%CN%
set E=%S%\Enum\ACPI\QCOM2519\2^&daba3ff^&0
reg add "%S%\Services\qcpep" /v Type /t REG_DWORD /d 1 /f >> %R% 2>&1
reg add "%S%\Services\qcpep" /v Start /t REG_DWORD /d 0 /f >> %R% 2>&1
reg add "%S%\Services\qcpep" /v ErrorControl /t REG_DWORD /d 1 /f >> %R% 2>&1
reg add "%S%\Services\qcpep" /v Group /t REG_SZ /d Base /f >> %R% 2>&1
reg add "%S%\Services\qcpep" /v ImagePath /t REG_EXPAND_SZ /d "\SystemRoot\System32\drivers\qcpep8250.sys" /f >> %R% 2>&1
reg add "%S%\Services\qcpep" /v DisplayName /t REG_SZ /d "elish SM8250 PEP" /f >> %R% 2>&1
reg add "%S%\Services\qcpep\Parameters\Wdf" /v KmdfLibraryVersion /t REG_SZ /d 1.15 /f >> %R% 2>&1
reg add "%C%" /v DriverDesc /t REG_SZ /d "elish SM8250 PEP" /f >> %R% 2>&1
reg add "%C%" /v ProviderName /t REG_SZ /d "elish" /f >> %R% 2>&1
reg add "%C%" /v DriverVersion /t REG_SZ /d "26.12.6.36" /f >> %R% 2>&1
reg add "%C%" /v DriverDate /t REG_SZ /d "12-6-2026" /f >> %R% 2>&1
reg add "%C%" /v MatchingDeviceId /t REG_SZ /d "acpi\qcom2519" /f >> %R% 2>&1
reg add "%C%" /v InfPath /t REG_SZ /d "oem96.inf" /f >> %R% 2>&1
reg add "%C%" /v InfSection /t REG_SZ /d "ElishPep.NT" /f >> %R% 2>&1
reg add "%E%" /v Service /t REG_SZ /d qcpep /f >> %R% 2>&1
reg add "%E%" /v Class /t REG_SZ /d System /f >> %R% 2>&1
reg add "%E%" /v ClassGUID /t REG_SZ /d %SYSCLASS% /f >> %R% 2>&1
reg add "%E%" /v Driver /t REG_SZ /d %SYSCLASS%\%CN% /f >> %R% 2>&1
reg add "%E%" /v Mfg /t REG_SZ /d "elish" /f >> %R% 2>&1
reg add "%E%" /v DeviceDesc /t REG_SZ /d "elish SM8250 PEP" /f >> %R% 2>&1
reg add "%E%" /v ConfigFlags /t REG_DWORD /d 0 /f >> %R% 2>&1
>> %R% echo PEP class key %CN%
exit /b 0

:final_gpu
reg add "%S%\Services\elishrgpu\Parameters" /v DisplayEnable /t REG_DWORD /d 1 /f >> %R% 2>&1
set "GPU0=%S%\Enum\ACPI\VEN_QCOM&DEV_253A&SUBSYS_MTP08250&REV_0510\0"
reg query "!GPU0!" > nul 2>&1 && reg add "!GPU0!" /v ConfigFlags /t REG_DWORD /d 1 /f >> %R% 2>&1
copy /y W:\elish\umd\elish-display.cmd "W:\ProgramData\Microsoft\Windows\Start Menu\Programs\StartUp\elish-display.cmd" >> %R% 2>&1
>> %R% echo final: screen on the Adreno (DisplayEnable 1, GPU0 disabled)
exit /b 0

:final_render
reg query "%S%\Services\elishrgpu" > nul 2>&1 && reg add "%S%\Services\elishrgpu\Parameters" /v DisplayEnable /t REG_DWORD /d 0 /f >> %R% 2>&1
set "GPU0=%S%\Enum\ACPI\VEN_QCOM&DEV_253A&SUBSYS_MTP08250&REV_0510\0"
reg query "!GPU0!" > nul 2>&1 && reg add "!GPU0!" /v ConfigFlags /t REG_DWORD /d 0 /f >> %R% 2>&1
if exist "W:\ProgramData\Microsoft\Windows\Start Menu\Programs\StartUp\elish-display.cmd" del "W:\ProgramData\Microsoft\Windows\Start Menu\Programs\StartUp\elish-display.cmd"
>> %R% echo final: screen on Microsoft Basic Display (DisplayEnable 0, GPU0 enabled)
exit /b 0

:arm_oneshot
rem one-shot service: runs gpufix.ps1 as SYSTEM about a minute after the next boot
> W:\elish\gpu\gpufix-run.cmd echo powershell -NoProfile -ExecutionPolicy Bypass -File C:\elish\gpu\gpufix.ps1
set K=%S%\Services\elishgpufix
reg add %K% /v Type /t REG_DWORD /d 16 /f >> %R% 2>&1
reg add %K% /v Start /t REG_DWORD /d 2 /f >> %R% 2>&1
reg add %K% /v ErrorControl /t REG_DWORD /d 0 /f >> %R% 2>&1
reg add %K% /v ImagePath /t REG_EXPAND_SZ /d "%%SystemRoot%%\System32\cmd.exe /c start /min C:\elish\gpu\gpufix-run.cmd" /f >> %R% 2>&1
reg add %K% /v ObjectName /t REG_SZ /d LocalSystem /f >> %R% 2>&1
exit /b 0

:no_part
echo ==== STOP: no single esp + Windows partition found ====
type X:\elish\gpt.log
type X:\elish\scan.log 2>nul
goto :end
:bk_fail
echo ==== STOP: backup failed, nothing changed ====
>> %R% echo STOP: backup failed, nothing changed
goto :done
:hive_fail
echo ==== STOP: SYSTEM hive could not be loaded ====
>> %R% echo STOP: SYSTEM hive could not be loaded
goto :done
:copy_fail
echo ==== STOP: a file copy failed (see result.txt); backup in %BK% ====
>> %R% echo STOP: a file copy failed; backup in %BK%
reg unload HKLM\ESYS >> %R% 2>&1
goto :done
:done
>> %R% echo ===== end
dir %R%
:end
for %%V in (W S) do if exist %%V:\ fsutil volume dismount %%V:
echo ==== agent finished.  Hold power + volume down 10-15 s (cable connected) ====
