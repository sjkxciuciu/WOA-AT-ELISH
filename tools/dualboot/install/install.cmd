@echo off
rem elish: staged Windows install from WinPE ramdisks (no keyboard).  Every
rem round runs this same script; X:\elish\chunks holds this round's piece(s)
rem of pro.esd.  Only partitions 35 (esp) and 36 (win) of disk 0 are written,
rem and only after their byte offsets match the 2026-10-25 GPT.
setlocal enabledelayedexpansion
cd /d X:\elish
set ESP_OFF=145549688832
set WIN_OFF=146086559744
echo ==== elish staged install, round files: & dir /b X:\elish\chunks

rem 1. disk 0 must be LUN0 (61880320 x 4K) and partitions 35/36 must sit at the planned offsets.
rawdisk find 61880320 > X:\elish\find.txt
type X:\elish\find.txt
find "PhysicalDrive0: 4096-byte sectors, 61880320 LBAs  <== match" X:\elish\find.txt >nul || goto :bad_disk
diskpart /s X:\elish\dp-check.txt > X:\elish\dp-check.log
find "%ESP_OFF%" X:\elish\dp-check.log >nul || goto :bad_disk
find "%WIN_OFF%" X:\elish\dp-check.log >nul || goto :bad_disk
echo [check] disk 0 = LUN0, partition 35 at %ESP_OFF%, partition 36 at %WIN_OFF%

rem 2. win partition: give it W:, format it only if it does not carry our marker yet.
diskpart /s X:\elish\dp-winletter.txt > X:\elish\dp-winletter.log
if exist W:\elish\elish-win.marker (
  echo [win] already prepared
) else (
  echo [win] formatting partition 36 as NTFS
  diskpart /s X:\elish\dp-winformat.txt > X:\elish\dp-winformat.log
  if not exist W:\ goto :bad_format
  mkdir W:\elish
  echo elish win partition, formatted in WinPE > W:\elish\elish-win.marker
)
if not exist W:\elish\elish-win.marker goto :bad_format
copy /y X:\elish\chunks.txt W:\elish\chunks.txt >nul
set LOG=W:\elish\log.txt
echo ---- round %DATE% %TIME% >> %LOG%

rem 3. copy and verify this round's piece(s).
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

rem 4. all pieces there?  (chunks.txt: one "name hash" line per part, then "pro.esd hash")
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
  echo ==== round done. Still missing:%MISSING%
  echo round done, missing:%MISSING% >> %LOG%
  goto :end
)

rem 5. join, verify, apply.
if not exist W:\Windows\System32\ntoskrnl.exe (
  echo [esd] joining pieces
  copy /y /b %PARTS% W:\elish\pro.esd >nul
  rawdisk sha256 W:\elish\pro.esd %ESDHASH% || goto :bad_esd
  echo [dism] applying Windows 11 Pro to W:\ - this takes a while
  mkdir W:\elish\scratch 2>nul
  dism /apply-image /imagefile:W:\elish\pro.esd /index:1 /applydir:W:\ /scratchdir:W:\elish\scratch >> %LOG%
  if errorlevel 1 goto :bad_dism
  echo pro.esd applied >> %LOG%
)
if not exist W:\Windows\System32\ntoskrnl.exe goto :bad_dism

rem 6. first boot without input; keep Windows from mounting the firmware FAT partitions.
mkdir W:\Windows\Panther 2>nul
copy /y X:\elish\unattend.xml W:\Windows\Panther\unattend.xml >nul
reg load HKLM\ELISHSYS W:\Windows\System32\config\SYSTEM >nul
reg add HKLM\ELISHSYS\ControlSet001\Services\mountmgr /v NoAutoMount /t REG_DWORD /d 1 /f >nul
reg unload HKLM\ELISHSYS >nul
echo unattend + NoAutoMount set >> %LOG%

rem 7. esp: FAT32 + boot files.
diskpart /s X:\elish\dp-espformat.txt > X:\elish\dp-espformat.log
if not exist S:\ goto :bad_esp
bcdboot W:\Windows /s S: /f UEFI /l zh-CN >> %LOG%
if errorlevel 1 goto :bad_esp
if not exist S:\EFI\Boot\bootaa64.efi goto :bad_esp
echo bcdboot done >> %LOG%
del /q W:\elish\pro.esd.part* 2>nul
echo ==== ALL DONE: Windows 11 Pro is on partition 36, boot files on partition 35 ====
echo ALL DONE >> %LOG%
goto :end

:bad_disk
echo ==== STOP: disk 0 / partition offsets do not match, nothing written ====
type X:\elish\dp-check.log
goto :end
:bad_format
echo ==== STOP: could not prepare W: ====
type X:\elish\dp-winformat.log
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
:bad_esp
echo ==== STOP: esp / bcdboot failed ====
type X:\elish\dp-espformat.log
goto :end
:end
echo ==== end ====
