@echo off
rem elish one-click installer, WinPE side.  The same script runs in all three
rem rounds; each round's ramdisk carries one piece of pro.esd.  The PC passes
rem its choices with v170 "fastboot getvar arg:A=<android GiB> R=<round> C=<country>"
rem (ACPI table ELAR, read by elisharg).
rem   round 1: split userdata (gptsplit apply), format win (NTFS) + esp (FAT32)
rem   round 2..: the GPT must already match (gptsplit plan), nothing reformatted
rem   when all pieces are on W:  apply Windows, drivers, boot files.
rem Only LUN0's GPT, its new esp and its new win partition are written.
setlocal enabledelayedexpansion
cd /d X:\elish
set LOG=X:\elish\log.txt

echo ==== elish one-click installer ====
elisharg X:\elish\arg.cmd || goto :no_arg
call X:\elish\arg.cmd
if not defined ARG_A goto :no_arg
if not defined ARG_R goto :no_arg
if not defined ARG_C set ARG_C=CN
echo [arg] Android %ARG_A% GiB, round %ARG_R%, Wi-Fi country %ARG_C%

rem 1. partitions
if "%ARG_R%"=="1" (
  echo [gpt] splitting userdata: Android %ARG_A% GiB, the rest for Windows
  gptsplit apply auto %ARG_A% X:\elish\gpt.cmd X:\elish || goto :bad_gpt
) else (
  gptsplit plan auto %ARG_A% X:\elish\gpt.cmd || goto :bad_gpt
)
call X:\elish\gpt.cmd
echo [gpt] esp = partition %ESP_NUM%, win = partition %WIN_NUM% (%WIN_MIB% MiB)
diskpart /s X:\elish\dp-rescan.txt > nul
(echo select disk 0& echo select partition %WIN_NUM%& echo assign letter=W noerr) > X:\elish\dp-win.txt
(echo select disk 0& echo select partition %WIN_NUM%& echo format fs=ntfs quick label=Windows& echo assign letter=W noerr) > X:\elish\dp-winformat.txt
(echo select disk 0& echo select partition %ESP_NUM%& echo format fs=fat32 quick label=ESP& echo assign letter=S noerr) > X:\elish\dp-espformat.txt
(echo select disk 0& echo select partition %ESP_NUM%& echo detail partition& echo select partition %WIN_NUM%& echo detail partition) > X:\elish\dp-check.txt
diskpart /s X:\elish\dp-check.txt > X:\elish\dp-check.log
find "%ESP_OFF%" X:\elish\dp-check.log >nul || goto :bad_disk
find "%WIN_OFF%" X:\elish\dp-check.log >nul || goto :bad_disk
echo [check] disk 0 partitions %ESP_NUM%/%WIN_NUM% at %ESP_OFF%/%WIN_OFF%

if "%ARG_R%"=="1" (
  echo [win] formatting partition %WIN_NUM% as NTFS
  diskpart /s X:\elish\dp-winformat.txt > X:\elish\dp-winformat.log
  if not exist W:\ goto :bad_format
  mkdir W:\elish
  echo elish win partition, android %ARG_A% GiB > W:\elish\elish-win.marker
  copy /y X:\elish\gpt-*-old.bin W:\elish\ >nul
) else (
  diskpart /s X:\elish\dp-win.txt > X:\elish\dp-win.log
)
if not exist W:\elish\elish-win.marker goto :bad_format
set LOG=W:\elish\log.txt
copy /y X:\elish\chunks.txt W:\elish\chunks.txt >nul
echo ---- round %ARG_R% %DATE% %TIME% >> %LOG%

rem 2. this round's piece(s)
for %%F in (X:\elish\chunks\*) do (
  set OK=
  for /f "tokens=1,2" %%A in (X:\elish\chunks.txt) do if /i "%%A"=="%%~nxF" set WANT=%%B
  if exist W:\elish\%%~nxF (
    rawdisk sha256 W:\elish\%%~nxF !WANT! >nul && set OK=1
  )
  if defined OK (
    echo [copy] %%~nxF already on W: and verified
  ) else (
    echo [copy] %%~nxF ...
    copy /y %%F W:\elish\%%~nxF >nul
    rawdisk sha256 W:\elish\%%~nxF !WANT! || goto :bad_copy
  )
  echo %%~nxF verified >> %LOG%
)

rem 3. all pieces there?
set MISSING=
set PARTS=
for /f "tokens=1,2" %%A in (W:\elish\chunks.txt) do (
  if /i not "%%A"=="pro.esd" (
    if exist W:\elish\%%A (
      rawdisk sha256 W:\elish\%%A %%B >nul || set MISSING=!MISSING! %%A
    ) else (
      set MISSING=!MISSING! %%A
    )
    if defined PARTS (set PARTS=!PARTS!+W:\elish\%%A) else (set PARTS=W:\elish\%%A)
  ) else (
    set ESDHASH=%%B
  )
)
if defined MISSING (
  echo ==== ROUND %ARG_R% DONE. Still missing:%MISSING% ====
  echo round %ARG_R% done, missing:%MISSING% >> %LOG%
  goto :end
)

rem 4. join, verify, apply
if not exist W:\Windows\System32\ntoskrnl.exe (
  echo [esd] joining pieces
  copy /y /b %PARTS% W:\elish\pro.esd >nul
  rawdisk sha256 W:\elish\pro.esd %ESDHASH% || goto :bad_esd
  echo [dism] applying Windows 11 Pro - this takes a while
  mkdir W:\elish\scratch 2>nul
  dism /apply-image /imagefile:W:\elish\pro.esd /index:1 /applydir:W:\ /scratchdir:W:\elish\scratch >> %LOG%
  if errorlevel 1 goto :bad_dism
  echo pro.esd applied >> %LOG%
)
if not exist W:\Windows\System32\ntoskrnl.exe goto :bad_dism

rem 5. first boot without input; drivers.
mkdir W:\Windows\Panther 2>nul
copy /y X:\elish\unattend.xml W:\Windows\Panther\unattend.xml >nul
call X:\elish\drivers.cmd || goto :bad_drivers

rem 6. esp: FAT32, boot files, boot options
diskpart /s X:\elish\dp-espformat.txt > X:\elish\dp-espformat.log
if not exist S:\ goto :bad_esp
bcdboot W:\Windows /s S: /f UEFI /l zh-CN >> %LOG%
if errorlevel 1 goto :bad_esp
if not exist S:\EFI\Boot\bootaa64.efi goto :bad_esp
set B=bcdedit /store S:\EFI\Microsoft\Boot\BCD
%B% /set {default} testsigning on >> %LOG%
%B% /set {default} recoveryenabled No >> %LOG%
%B% /set {default} bootstatuspolicy IgnoreAllFailures >> %LOG%
%B% /set {bootmgr} timeout 0 >> %LOG%
mkdir S:\elish 2>nul
echo bcdboot done >> %LOG%
del /q W:\elish\pro.esd.part* W:\elish\pro.esd 2>nul
rmdir /s /q W:\elish\scratch 2>nul
echo ==== ALL DONE: Windows is installed ====
echo ALL DONE >> %LOG%
echo ALL DONE > S:\elish\result.txt
goto :end

:no_arg
echo ==== STOP: no installer arguments from the PC (needs UEFI v170) ====
goto :end
:bad_gpt
echo ==== STOP: partition table step failed, see above ====
goto :end
:bad_disk
echo ==== STOP: partition offsets do not match, nothing written ====
type X:\elish\dp-check.log
goto :end
:bad_format
echo ==== STOP: could not prepare W: ====
goto :end
:bad_copy
echo ==== STOP: copied piece does not verify ====
goto :end
:bad_esd
echo ==== STOP: joined pro.esd does not verify ====
goto :end
:bad_dism
echo ==== STOP: dism apply failed, see W:\elish\log.txt ====
goto :end
:bad_drivers
echo ==== STOP: driver step failed ====
goto :end
:bad_esp
echo ==== STOP: esp / bcdboot failed ====
type X:\elish\dp-espformat.log
goto :end
:end
rem The round ends with a power cut: without this the file system caches are
rem lost (a copied piece of pro.esd vanishes from W:, boot files from S:).
for %%V in (W S) do if exist %%V:\ fsutil volume dismount %%V:
echo ==== agent finished.  Hold power 10-15 s (cable connected) ====
