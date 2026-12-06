rem W1d: elishrgpu 0.1.2 bluescreens at boot (first boot with it loaded at boot; the W1c
rem one-shot never ran).  Offline: overwrite the driver-store copy that ImagePath points to
rem with build 0x0104 (DDI trace, write-through log every second, no free on remove), as the
rem PEP is replaced.  One-shot elishfix only records device state and the log (no install).
rem Undo: jobs\w1b-off.cmd.
rem 2026-11-15 W1f: same job, now ships build 0x0106 (threads joined before unload: the W1e
rem bluescreen) and the one-shot also records the device problem code and dxgkrnl/PnP events.
rem W1g: also writes UserModeDriverName into the adapter's driver key (see below).
if not exist X:\elish\gpukmd\elishrgpu.sys (echo no W1d driver in the PE image & goto :end)
rem W1l: save the crash-dump header the last bugcheck left at the start of pagefile.sys
rem ("PAGEDU64", BugCheckCode at 0x38, parameters at 0x40) before Windows boots again.
if not exist W:\elish mkdir W:\elish
X:\elish\tools\headgrab.exe W:\pagefile.sys 256 > W:\elish\pfhead.txt 2>&1
type W:\elish\pfhead.txt
reg load HKLM\ESYS0 W:\Windows\System32\config\SYSTEM
reg query HKLM\ESYS0\ControlSet001\Control\CrashControl >> W:\elish\pfhead.txt 2>&1
rem W1l: keep the bluescreen on screen.  The 2 s reset was Windows' own AutoReboot (the UEFI
rem already disables the APSS watchdog), so the stop code can be photographed.
reg add HKLM\ESYS0\ControlSet001\Control\CrashControl /v AutoReboot /t REG_DWORD /d 0 /f
rem W2b5 (2026-11-16): TDR detection off while completions are being debugged (W2b2-W2b4: every
rem lost completion became a TDR and a 0x119 bugcheck, losing the log).  Undo: delete TdrLevel.
rem W2c (2026-11-16): completions work since W2b6, so TDR goes back on: TdrLevel 3 = Windows'
rem default (recover).  Written, not deleted (the value stays, with the default meaning).
reg add HKLM\ESYS0\ControlSet001\Control\GraphicsDrivers /v TdrLevel /t REG_DWORD /d 3 /f
reg unload HKLM\ESYS0
set DONE=
for /d %%D in (W:\Windows\System32\DriverStore\FileRepository\elishrgpu.inf_arm64_*) do (
  copy /y X:\elish\gpukmd\elishrgpu.sys %%D\elishrgpu.sys
  dir %%D\elishrgpu.sys
  set DONE=1
)
if not defined DONE (echo elishrgpu store folder missing & goto :end)
copy /y X:\elish\gpukmd\* W:\elish\gpukmd\
if exist W:\Windows\elish-gpu-kmd.log copy /y W:\Windows\elish-gpu-kmd.log W:\elish\kmd-w1c.log
if exist W:\elish\fix.log copy /y W:\elish\fix.log W:\elish\fix-w1c.log
rem W3b: keep the previous vktest log too (overwritten by the next run).
if exist W:\elish\vktest.log copy /y W:\elish\vktest.log W:\elish\vktest-prev.log
> W:\elish\fix.cmd echo sc delete elishfix
rem Wi-Fi W8 (2026-12-01): antenna-setting sweep as SYSTEM first (about 8 min), then the usual fix.cmd steps.
if exist X:\elish\tools\wifi\wifi-sweep.ps1 >> W:\elish\fix.cmd echo powershell -NoProfile -ExecutionPolicy Bypass -File C:\elish\wifi\wifi-sweep.ps1
rem usbv5-off (2026-12-01): ELUS (UEFI USB/SMMU results) into a fresh wifi-w1.log, 60 s after start.
rem (writes C:\elish\elus.log; the Wi-Fi launcher appends it to wifi-w1.log at its end)
if exist X:\elish\tools\wifi\elus-read.ps1 >> W:\elish\fix.cmd echo ping -n 61 127.0.0.1 ^> nul
if exist X:\elish\tools\wifi\elus-read.ps1 >> W:\elish\fix.cmd echo powershell -NoProfile -ExecutionPolicy Bypass -File C:\elish\wifi\elus-read.ps1
rem W2b: the driver attaches to the GPU about 95 s after boot (after the PEP's run), so wait
rem longer, without the ping lines in the log, then run the D3DKMT test client.
if exist X:\elish\tools\eltest.exe copy /y X:\elish\tools\eltest.exe W:\elish\eltest.exe
rem W3a (2026-11-16): turnip + vktest go to C:\elish\vk (vktest loads vulkan_freedreno.dll beside it).
if not exist W:\elish\vk mkdir W:\elish\vk
if exist X:\elish\tools\vk\vktest.exe copy /y X:\elish\tools\vk\* W:\elish\vk\
dir W:\elish\vk
rem W3e (2026-11-17): register turnip with the Khronos Vulkan loader like a normal driver:
rem vulkan-1.dll (loader, llvm-mingw build of Vulkan-Loader SDK 1.4.313) into System32 (Windows
rem has none here), and the ICD manifest C:\elish\vk\elish_icd.json under
rem HKLM\SOFTWARE\Khronos\Vulkan\Drivers (value name = manifest path, DWORD 0 = enabled).
if exist W:\elish\vk\vulkan-1.dll copy /y W:\elish\vk\vulkan-1.dll W:\Windows\System32\vulkan-1.dll
if exist W:\elish\vk\vulkaninfo.exe copy /y W:\elish\vk\vulkaninfo.exe W:\Windows\System32\vulkaninfo.exe
dir W:\Windows\System32\vulkan-1.dll W:\Windows\System32\vulkaninfo.exe
reg load HKLM\ESOFT W:\Windows\System32\config\SOFTWARE
reg add "HKLM\ESOFT\Khronos\Vulkan\Drivers" /v "C:\elish\vk\elish_icd.json" /t REG_DWORD /d 0 /f
reg query "HKLM\ESOFT\Khronos\Vulkan\Drivers"
reg unload HKLM\ESOFT
if exist W:\elish\vktest-loader.log copy /y W:\elish\vktest-loader.log W:\elish\vktest-loader-prev.log
rem W3f (2026-11-17): on-screen test (win32 WSI) in the user's session: a launcher in the
rem all-users Startup folder runs vkpresent then vkcube once, ~200 s after logon; it only runs
rem when present-pending.txt holds 1 (written here, set to 0 by the launcher).
if exist W:\elish\vk\elish-vk-present.cmd copy /y W:\elish\vk\elish-vk-present.cmd "W:\ProgramData\Microsoft\Windows\Start Menu\Programs\StartUp\elish-vk-present.cmd"
> W:\elish\vk\present-pending.txt echo 1
> W:\elish\vk\present-done.txt echo 0
rem D1b-3g (2026-11-21, user asked): marker NO-TESTS in the KMD package = no tests at all this boot
rem (on-screen launcher skipped, no boot probes / eltest / vktest in fix.cmd; logs are still collected).
if exist X:\elish\gpukmd\NO-TESTS > W:\elish\vk\present-pending.txt echo 0
if exist X:\elish\gpukmd\NO-TESTS > W:\elish\vk\present-done.txt echo 1
if exist X:\elish\gpukmd\NO-TESTS echo NO-TESTS marker: all tests off
dir "W:\ProgramData\Microsoft\Windows\Start Menu\Programs\StartUp"
if exist W:\elish\vkpresent.log copy /y W:\elish\vkpresent.log W:\elish\vkpresent-prev.log
rem W4a (2026-11-17): DXVK (D3D11 on Vulkan) app-local beside d3d11test in C:\elish\dxvk (not in
rem System32: only programs that carry these DLLs use them); the launcher runs d3d11test.
if not exist W:\elish\dxvk mkdir W:\elish\dxvk
if not exist W:\elish\dxvk-log mkdir W:\elish\dxvk-log
if exist X:\elish\tools\dxvk\d3d11.dll copy /y X:\elish\tools\dxvk\* W:\elish\dxvk\
dir W:\elish\dxvk
rem W5a (2026-11-17): D3D12 = vkd3d-proton (d3d12.dll, d3d12core.dll) + DXVK dxgi.dll, app-local
rem beside d3d12test in C:\elish\d3d12; the launcher runs d3d12test after d3d11test.
if not exist W:\elish\d3d12 mkdir W:\elish\d3d12
rem Wi-Fi W1 (2026-11-29): read-only Wi-Fi diagnostics once at logon (C:\elish\wifi-w1.log).
if exist X:\elish\tools\wifi\elish-wifi-w1.cmd (
  if not exist W:\elish\wifi mkdir W:\elish\wifi
  copy /y X:\elish\tools\wifi\* W:\elish\wifi\
  rem 2026-11-29: Wi-Fi diagnostics launcher no longer installed (user removed the tests)
  rem 2026-12-01 W5: one-shot raw-BSS dump; the launcher deletes itself after one run.
  copy /y X:\elish\tools\wifi\elish-wifi-w1.cmd "W:\ProgramData\Microsoft\Windows\Start Menu\Programs\StartUp\elish-wifi-w1.cmd"
  rem W9: launcher scans again (6 rounds) and appends C:\elish\elus.log at its end.
  > W:\elish\wifi\wifi-pending.txt echo 1
  if exist W:\elish\wifi-w1.log move /y W:\elish\wifi-w1.log W:\elish\wifi-w1-before-w5.log
  echo Wi-Fi W1 diagnostics armed
  rem W4 (2026-11-29): the chip's OTP board id is 0xff, so qcwlan tries bdwlan.eff first, then the default
  rem bdwlan.elf (Huawei's).  Put Xiaomi's own elish BDF (stock Android bdwlan.elf, A3EE9DE2) there as
  rem bdwlan.eff - nothing is overwritten; to undo, replace bdwlan.eff with a copy of bdwlan.elf.
  rem W6a (2026-12-01): the W4 file was the ROM's generic bdwlan.elf; the elish (M2105K81AC = K81) board file in
  rem the ROM modem.img is bd_k81.elf (D982AF0A).  Use it as bdwlan.eff when present; firmware untouched.
  if exist X:\elish\tools\wifi\bd-k81.elf (
    copy /y X:\elish\tools\wifi\bd-k81.elf W:\Windows\System32\drivers\bdwlan.eff
    fc /b X:\elish\tools\wifi\bd-k81.elf W:\Windows\System32\drivers\bdwlan.eff > nul && echo bdwlan.eff = bd_k81 BDF verified
  ) else (
    if exist X:\elish\tools\wifi\bdwlan-elish.elf copy /y X:\elish\tools\wifi\bdwlan-elish.elf W:\Windows\System32\drivers\bdwlan.eff
  )
  rem W6b (2026-12-01): Xiaomi's own QCA6390 firmware set from the elish ROM in place of Huawei's (the INF loads
  rem wlanfw20.mbn, m3.bin, bdwlan.elf from System32\drivers).  Originals kept once as *.huawei; to undo, copy them back.
  rem (full paths: a %%var%% set inside this if-block would expand empty)
  rem W6c: W6b is OFF - the Android amss20 was already tried on 2026-10-26 (HANDOFF fwtest/v167): qcwlan rejects its
  rem QMI mem request ("large block size"), wait fw ready fail.  Keep Huawei's Windows firmware + m3; only the
  rem default board file bdwlan.elf becomes bd_k81 (in case bdwlan.eff is never read).  Undo: copy bdwlan.elf.huawei back.
  rem W9 (2026-12-01): firmware + m3 from the x64 Atheros/Qualcomm package 1.0.0.1769 (Microsoft Update Catalog,
  rem QCA6390 WLAN.HST.1.0.1.c1-00833 V2_TO_X86, used on x86 laptops) in place of Huawei's c8-00400; driver
  rem stays Huawei ARM64 1.0.1760.20.  Huawei originals kept once as *.huawei; undo = copy them back.
  if exist X:\elish\tools\wifi\ath\wlanfw20.mbn (
    if not exist W:\Windows\System32\drivers\wlanfw20.mbn.huawei copy /y W:\Windows\System32\drivers\wlanfw20.mbn W:\Windows\System32\drivers\wlanfw20.mbn.huawei
    if not exist W:\Windows\System32\drivers\m3.bin.huawei copy /y W:\Windows\System32\drivers\m3.bin W:\Windows\System32\drivers\m3.bin.huawei
    copy /y X:\elish\tools\wifi\ath\wlanfw20.mbn W:\Windows\System32\drivers\wlanfw20.mbn
    copy /y X:\elish\tools\wifi\ath\m3.bin W:\Windows\System32\drivers\m3.bin
    echo W9 Atheros 1769 firmware + m3 installed
  )
  rem W12 (2026-12-03): Xiaomi's own Android firmware (elish ROM /image/qca6390: amss20.bin WLAN.HST.1.0.1.r1-01134,
  rem m3.bin, regdb.bin).  On 2026-10-26 qcwlan rejected its QMI mem request ("large block size"); the gate is the
  rem registry value EnableFirmwareLargeMemoryBlock (driver table, off 0x5b, default 0), set to 1 below.
  rem Huawei originals stay as *.huawei; Atheros copy kept on the PC (work\dualboot\wifi\ath-1769-tested).
  if exist X:\elish\tools\wifi\xm\amss20.bin (
    if not exist W:\Windows\System32\drivers\wlanfw20.mbn.huawei copy /y W:\Windows\System32\drivers\wlanfw20.mbn W:\Windows\System32\drivers\wlanfw20.mbn.huawei
    if not exist W:\Windows\System32\drivers\m3.bin.huawei copy /y W:\Windows\System32\drivers\m3.bin W:\Windows\System32\drivers\m3.bin.huawei
    copy /y X:\elish\tools\wifi\xm\amss20.bin W:\Windows\System32\drivers\wlanfw20.mbn
    copy /y X:\elish\tools\wifi\xm\m3.bin W:\Windows\System32\drivers\m3.bin
    copy /y X:\elish\tools\wifi\xm\regdb.bin W:\Windows\System32\drivers\regdb.bin
    echo W12 Xiaomi Android firmware + m3 + regdb installed
  )
  if exist X:\elish\tools\wifi\bd-k81.elf (
    if not exist W:\Windows\System32\drivers\bdwlan.elf.huawei copy /y W:\Windows\System32\drivers\bdwlan.elf W:\Windows\System32\drivers\bdwlan.elf.huawei
    copy /y X:\elish\tools\wifi\bd-k81.elf W:\Windows\System32\drivers\bdwlan.elf
    echo W6c bdwlan.elf = bd_k81, firmware stays Huawei
  )
  dir W:\Windows\System32\drivers\bdwlan.* W:\Windows\System32\drivers\wlanfw* W:\Windows\System32\drivers\m3* W:\Windows\System32\drivers\regdb*
  rem W2: qcwlan's own debug log through the ETW AutoLogger ElishQcwlan (same settings as wifi\qclog.cmd)
  reg load HKLM\ESYS W:\Windows\System32\config\SYSTEM
  rem W10 (2026-12-03): qcwlan debug log back ON for one run (W2 values: level 7, output 1, AutoLogger Start 1)
  reg add "HKLM\ESYS\ControlSet001\Services\qcwlan\Parameters" /v MPGlobalDebugLevel /t REG_DWORD /d 7 /f
  reg add "HKLM\ESYS\ControlSet001\Services\qcwlan\Parameters" /v MPGlobalDebugComponents /t REG_DWORD /d 0xffffffff /f
  reg add "HKLM\ESYS\ControlSet001\Services\qcwlan\Parameters" /v GlobalDebugLogOutput /t REG_DWORD /d 1 /f
  rem W12: same value also under the service key, in case this table is read from there
  reg add "HKLM\ESYS\ControlSet001\Services\qcwlan\Parameters" /v EnableFirmwareLargeMemoryBlock /t REG_DWORD /d 1 /f
  reg add "HKLM\ESYS\ControlSet001\Control\WMI\Autologger\ElishQcwlan" /v Start /t REG_DWORD /d 1 /f
  reg add "HKLM\ESYS\ControlSet001\Control\WMI\Autologger\ElishQcwlan" /v Guid /t REG_SZ /d {7d1e0e4a-5b8f-4c51-9f6e-e1157a6c0d01} /f
  reg add "HKLM\ESYS\ControlSet001\Control\WMI\Autologger\ElishQcwlan" /v FileName /t REG_SZ /d "%%SystemRoot%%\System32\LogFiles\WMI\ElishQcwlan.etl" /f
  reg add "HKLM\ESYS\ControlSet001\Control\WMI\Autologger\ElishQcwlan" /v FileMax /t REG_DWORD /d 24 /f
  reg add "HKLM\ESYS\ControlSet001\Control\WMI\Autologger\ElishQcwlan" /v BufferSize /t REG_DWORD /d 64 /f
  reg add "HKLM\ESYS\ControlSet001\Control\WMI\Autologger\ElishQcwlan" /v MinimumBuffers /t REG_DWORD /d 16 /f
  reg add "HKLM\ESYS\ControlSet001\Control\WMI\Autologger\ElishQcwlan" /v MaximumBuffers /t REG_DWORD /d 64 /f
  reg add "HKLM\ESYS\ControlSet001\Control\WMI\Autologger\ElishQcwlan" /v FlushTimer /t REG_DWORD /d 1 /f
  for %%g in ({bb6f5b93-635c-47be-816f-e895e77064a8} {9edeb0ab-991a-4ed4-9672-8d5f3d3adf8b}) do reg add "HKLM\ESYS\ControlSet001\Control\WMI\Autologger\ElishQcwlan\%%g" /v Enabled /t REG_DWORD /d 1 /f
  for %%g in ({bb6f5b93-635c-47be-816f-e895e77064a8} {9edeb0ab-991a-4ed4-9672-8d5f3d3adf8b}) do reg add "HKLM\ESYS\ControlSet001\Control\WMI\Autologger\ElishQcwlan\%%g" /v EnableLevel /t REG_DWORD /d 0xff /f
  for %%g in ({bb6f5b93-635c-47be-816f-e895e77064a8} {9edeb0ab-991a-4ed4-9672-8d5f3d3adf8b}) do reg add "HKLM\ESYS\ControlSet001\Control\WMI\Autologger\ElishQcwlan\%%g" /v MatchAnyKeyword /t REG_QWORD /d 0xffffffffffffffff /f
  reg query "HKLM\ESYS\ControlSet001\Control\WMI\Autologger\ElishQcwlan" /s
  rem W3 (2026-11-29) turned Bluetooth off for one boot (coex test: not the cause); W4 restores it.
  rem The value before is saved once to W:\elish\wifi\elishbt-start-before.txt; W4 puts it back.
  if not exist W:\elish\wifi\elishbt-start-before.txt reg query "HKLM\ESYS\ControlSet001\Services\elishbt" /v Start > W:\elish\wifi\elishbt-start-before.txt 2>&1
  rem W4: Bluetooth back on (saved value before W3 was 3 = demand start)
  reg add "HKLM\ESYS\ControlSet001\Services\elishbt" /v Start /t REG_DWORD /d 3 /f
  reg query "HKLM\ESYS\ControlSet001\Services\elishbt" /v Start
  rem W7 (2026-12-01): hidden qcwlan scan params (table in qcwlan6800sc81.sys .data; defaults/ranges read from it):
  rem scanParamsConfigEnable 0 -> 1 (else the dwell values are ignored), min/max dwell active 50/110 -> 60/120,
  rem passive 50/110 -> 110/150 ms (a beacon every ~102 ms), adaptive dwell off: adaptivescanenable 1 -> 0,
  rem initadaptivedwellmode 1 -> 4, hostscanadaptivedwellmode 0 -> 4 (4 = static in qcacld), randomize list 1 -> 0.
  rem Undo: delete these values from the adapter's Class key.
  rem (WinPE has no findstr: split each line on \ and keep only lines that start with HKEY_LOCAL_MACHINE)
  for /f "tokens=1,* delims=\" %%a in ('reg query "HKLM\ESYS\ControlSet001\Control\Class\{4d36e972-e325-11ce-bfc1-08002be10318}" /s /f "QCA639x" /d') do if /i "%%a"=="HKEY_LOCAL_MACHINE" (
    echo W7 class key %%a\%%b
    reg add "%%a\%%b" /v scanParamsConfigEnable /t REG_DWORD /d 1 /f
    reg add "%%a\%%b" /v minDwellTimeActive /t REG_DWORD /d 60 /f
    reg add "%%a\%%b" /v maxDwellTimeActive /t REG_DWORD /d 120 /f
    reg add "%%a\%%b" /v minDwellTimePassive /t REG_DWORD /d 110 /f
    reg add "%%a\%%b" /v maxDwellTimePassive /t REG_DWORD /d 150 /f
    reg add "%%a\%%b" /v adaptivescanenable /t REG_DWORD /d 0 /f
    reg add "%%a\%%b" /v initadaptivedwellmode /t REG_DWORD /d 4 /f
    reg add "%%a\%%b" /v hostscanadaptivedwellmode /t REG_DWORD /d 4 /f
    reg add "%%a\%%b" /v randomizeScanChannelListEnable /t REG_DWORD /d 0 /f
    rem W9: Huawei-only INF value (x86 Atheros INF does not set it; driver default 0)
    reg add "%%a\%%b" /v specialCountryEnable /t REG_DWORD /d 0 /f
    rem W10: ANI off (enableANI 2 -> 0, range 0-2): CCK noise immunity may make the 2.4 GHz CCK detector deaf
    reg add "%%a\%%b" /v enableANI /t REG_DWORD /d 2 /f
    rem W11 (2026-12-03): W10 ETL shows "do calibration 0" and no wlfw_cal_*.bin - the chip never runs its cold-boot
    rem calibration (Android cnss does).  DoColdCalibration 0 -> 1 (driver table: range 0-1).  ANI back to default 2.
    reg add "%%a\%%b" /v DoColdCalibration /t REG_DWORD /d 1 /f
    rem W12: let the Android firmware's large QMI memory blocks through (default 0 = reject)
    reg add "%%a\%%b" /v EnableFirmwareLargeMemoryBlock /t REG_DWORD /d 1 /f
    reg query "%%a\%%b" /v scanParamsConfigEnable
  )
  reg unload HKLM\ESYS
  if not exist W:\ElishDrivers\etl-archive mkdir W:\ElishDrivers\etl-archive
  for %%f in (W:\Windows\System32\LogFiles\WMI\ElishQcwlan.etl*) do move /y "%%f" W:\ElishDrivers\etl-archive\
)
rem G1 (2026-11-29): x64 kit for games running under x64 emulation: x64 turnip (same WDDM backend) in
rem C:\elish\vk64, x64 DXVK (d3d8/9/10/11 + dxgi) in C:\elish\dxvk64, x64 vkd3d-proton in C:\elish\d3d1264,
rem each with an x64 vulkan-1.dll (System32 holds the ARM64 loader, which x64 processes cannot load).
rem The x64 manifest is registered next to the ARM64 one: each loader skips the DLL of the other arch.
rem A Startup launcher runs the three x64 tests once (g1-pending.txt), independent of NO-TESTS.
if exist X:\elish\tools\g1\vk64\vulkan_freedreno.dll (
  if not exist W:\elish\vk64 mkdir W:\elish\vk64
  if not exist W:\elish\dxvk64 mkdir W:\elish\dxvk64
  if not exist W:\elish\d3d1264 mkdir W:\elish\d3d1264
  if not exist W:\elish\dxvk-log64 mkdir W:\elish\dxvk-log64
  copy /y X:\elish\tools\g1\vk64\* W:\elish\vk64\
  copy /y X:\elish\tools\g1\dxvk64\* W:\elish\dxvk64\
  copy /y X:\elish\tools\g1\d3d1264\* W:\elish\d3d1264\
  reg load HKLM\ESOFT W:\Windows\System32\config\SOFTWARE
  rem S1c: the loader drops manifests whose FILE NAME repeats (elish_icd.json twice) - the x64 one has its own name
  reg add "HKLM\ESOFT\Khronos\Vulkan\Drivers" /v "C:\elish\vk64\elish_icd_x64.json" /t REG_DWORD /d 0 /f
  rem S1c: the S1 entry with the duplicate name is switched off (value 1 = disabled), not deleted
  reg add "HKLM\ESOFT\Khronos\Vulkan\Drivers" /v "C:\elish\vk64\elish_icd.json" /t REG_DWORD /d 1 /f
  reg query "HKLM\ESOFT\Khronos\Vulkan\Drivers"
  reg unload HKLM\ESOFT
  rem 2026-11-29: G1 test launcher no longer installed (user removed the tests)
  > W:\elish\vk64\g1-pending.txt echo 0
  echo G1 x64 kit installed
  dir W:\elish\vk64 W:\elish\dxvk64 W:\elish\d3d1264
)
i
if exist X:\elish\tools\d3d12\d3d12.dll copy /y X:\elish\tools\d3d12\* W:\elish\d3d12\
dir W:\elish\d3d12
rem D2a (2026-11-17): elishrgpu's D3D user-mode driver.  The driver key's UserModeDriverName has said
rem elishumd.dll since W1g; put the DLL where the runtime looks (System32 and the driver store folder
rem next to elishrgpu.sys).  sysd3d11test (system d3d11.dll, no DXVK) goes to C:\elish\umd.
if not exist W:\elish\umd mkdir W:\elish\umd
if exist X:\elish\tools\umd\elishumd.dll copy /y X:\elish\tools\umd\* W:\elish\umd\
if exist X:\elish\tools\umd\elishumd.dll copy /y X:\elish\tools\umd\elishumd.dll W:\Windows\System32\elishumd.dll
for /d %%D in (W:\Windows\System32\DriverStore\FileRepository\elishrgpu.inf_arm64_*) do if exist X:\elish\tools\umd\elishumd.dll copy /y X:\elish\tools\umd\elishumd.dll %%D\elishumd.dll
rem S1 (2026-11-29): elishumd.dll is now an ARM64X forwarder - ARM64 processes (dwm) -> elishumd_arm64.dll,
rem x64 processes under emulation (games) -> elishumd_x64.dll.  Both targets beside the forwarder in System32
rem and in the driver store folder (the runtime loads the UMD from there).
for %%U in (elishumd_arm64.dll elishumd_x64.dll) do if exist X:\elish\tools\umd\%%U copy /y X:\elish\tools\umd\%%U W:\Windows\System32\%%U
for /d %%D in (W:\Windows\System32\DriverStore\FileRepository\elishrgpu.inf_arm64_*) do for %%U in (elishumd_arm64.dll elishumd_x64.dll) do if exist X:\elish\tools\umd\%%U copy /y X:\elish\tools\umd\%%U %%D\%%U
for /d %%D in (W:\Windows\System32\DriverStore\FileRepository\elishrgpu.inf_arm64_*) do dir %%D\elishumd*.dll
dir W:\Windows\System32\elishumd*.dll
dir W:\Windows\System32\elishumd.dll W:\elish\umd
rem D1b-4c (2026-11-21): "PC screen only" at logon (two-display extended desktop, see the script).
if exist X:\elish\tools\umd\elish-display.cmd copy /y X:\elish\tools\umd\elish-display.cmd "W:\ProgramData\Microsoft\Windows\Start Menu\Programs\StartUp\elish-display.cmd"
if exist W:\Users\Public\elish-display.log ren W:\Users\Public\elish-display.log elish-display-prev-%RANDOM%%RANDOM%.log
rem D1b-3l (2026-11-21): install the PEP from the image too.  Until now only w1-install.cmd copied
rem X:\elish\pepc\qcpep8250.sys into the driver store; w1d-install never did, so PEP v0.36 staged in
rem pep-crumb did not reach the tablet on the D1b-3k flash.  The current file is kept first under a
rem new name (never overwritten) - copy it back to roll back.
set PEPF=W:\Windows\System32\DriverStore\FileRepository\qcpep.wd8250.inf_arm64_5946bbfc6d49db89
if exist X:\elish\pepc\qcpep8250.sys if exist %PEPF%\qcpep8250.sys copy /y %PEPF%\qcpep8250.sys W:\elish\qcpep-prev-%RANDOM%%RANDOM%.sys
if exist X:\elish\pepc\qcpep8250.sys if exist %PEPF%\qcpep8250.sys copy /y X:\elish\pepc\qcpep8250.sys %PEPF%\qcpep8250.sys
if exist %PEPF%\qcpep8250.sys certutil -hashfile %PEPF%\qcpep8250.sys SHA256
rem D1b-3l (2026-11-21): touch driver v9 (v7 + stuck-controller firmware re-download) travels in
rem the umd folder.  The driver binding is unchanged (Services\nt36xxx ImagePath), only the binary
rem is replaced; the first original is kept once as nt36xxx-v7.sys.bak (never overwritten).
if exist X:\elish\tools\umd\nt36xxx.sys if not exist W:\Windows\System32\drivers\nt36xxx-v7.sys.bak copy /y W:\Windows\System32\drivers\nt36xxx.sys W:\Windows\System32\drivers\nt36xxx-v7.sys.bak
if exist X:\elish\tools\umd\nt36xxx.sys copy /y X:\elish\tools\umd\nt36xxx.sys W:\Windows\System32\drivers\nt36xxx.sys
dir W:\Windows\System32\drivers\nt36xxx*
rem D1b-0b: elishumd's gate log file - every process (LogonUI, dwm.exe) may append (Everyone: modify).
rem D1b-3e: start a fresh log every install (the old one passed the 4 MB trace cap in D1b-3d);
rem the previous log is kept under a new name, never deleted.
rem D1b-4f (2026-11-22): the rename above never took effect on the tablet (umdgate.log kept every boot
rem since D1b-3e and passed the 4 MB trace cap - D1b-4e traced nothing).  Numbered names, a check,
rem and a copy fallback: the old content is always kept (renamed, or copied before the original is
rem emptied).  W:\elish\rotate.txt records what happened (printed by w1-log-touch.cmd).
> W:\elish\rotate.txt echo ==== rotate before
dir W:\elish\umdgate*.log >> W:\elish\rotate.txt 2>&1
set RN=0
:rotate_next
set /a RN+=1
if exist W:\elish\umdgate-old-%RN%.log goto rotate_next
if exist W:\elish\umdgate.log ren W:\elish\umdgate.log umdgate-old-%RN%.log
>> W:\elish\rotate.txt echo ren to umdgate-old-%RN%.log errorlevel %errorlevel%
if exist W:\elish\umdgate.log copy /y /b W:\elish\umdgate.log W:\elish\umdgate-old-%RN%.log >> W:\elish\rotate.txt 2>&1
if exist W:\elish\umdgate.log if exist W:\elish\umdgate-old-%RN%.log type nul > W:\elish\umdgate.log
>> W:\elish\rotate.txt echo ==== rotate after
dir W:\elish\umdgate*.log >> W:\elish\rotate.txt 2>&1
if exist W:\elish\umdgate.log ren W:\elish\umdgate.log umdgate-prev-%RANDOM%%RANDOM%.log
if not exist W:\elish\umdgate.log type nul > W:\elish\umdgate.log
icacls W:\elish\umdgate.log /grant *S-1-1-0:M
rem W4c (2026-11-17, user asked for shorter waits): no fixed 150 s / 60 s waits any more; each
rem step polls for the previous one to finish (the GPU tests still wait for the on-screen ones).
> W:\elish\vk\chain-done.txt echo 0
>> W:\elish\fix.cmd echo echo ==== devices
>> W:\elish\fix.cmd echo pnputil /enum-devices /class Display
>> W:\elish\fix.cmd echo pnputil /enum-devices /instanceid "ROOT\DISPLAY\0000" /drivers
>> W:\elish\fix.cmd echo sc query elishrgpu
rem D1b-3b: device-creation probes at boot as SYSTEM (no desktop needed): what dxgi's
rem CheckInterfaceSupport(ID3D10Device) and DWM-style D3D11CreateDevice calls return on the tablet.
if exist X:\elish\gpukmd\NO-TESTS >> W:\elish\fix.cmd echo goto skip_probes
>> W:\elish\fix.cmd echo if exist C:\elish\umd\sysd3d11test.exe C:\elish\umd\sysd3d11test.exe --probe ^> C:\elish\probe-boot.log 2^>^&1
>> W:\elish\fix.cmd echo ping -n 41 127.0.0.1 ^> nul
>> W:\elish\fix.cmd echo if exist C:\elish\umd\sysd3d11test.exe C:\elish\umd\sysd3d11test.exe --probe ^> C:\elish\probe-boot2.log 2^>^&1
>> W:\elish\fix.cmd echo :skip_probes
rem D1b-6k (2026-11-26): rendering check on the real adapter - dwmcmp draws 20 compositor-style
rem scenes with elishumd+zink+turnip+elishrgpu and with WARP and compares them pixel by pixel (the
rem PC run of the same scenes through elishumd+zink passed 20/20).  Started 120 s after this point so
rem dwm has moved to the Adreno; result in C:\elish\dwmcmp.log, failing scenes as BMPs in C:\elish\umd.
>> W:\elish\fix.cmd echo ping -n 121 127.0.0.1 ^> nul
>> W:\elish\fix.cmd echo if exist C:\elish\umd\dwmcmp.exe C:\elish\umd\dwmcmp.exe --adapter ^> C:\elish\dwmcmp.log 2^>^&1
>> W:\elish\fix.cmd echo echo dwmcmp exit %%errorlevel%% ^>^> C:\elish\dwmcmp.log
rem D1a (2026-11-17): the screen's device GPU0 (Microsoft Basic Display Adapter today): resources
rem (registers, the 4 level interrupts) and driver, for the D1 display takeover design.
>> W:\elish\fix.cmd echo pnputil /enum-devices /instanceid "ACPI\VEN_QCOM&DEV_253A&SUBSYS_MTP08250&REV_0510\0" /resources /drivers
>> W:\elish\fix.cmd echo reg query "HKLM\SYSTEM\CurrentControlSet\Control\GraphicsDrivers\Configuration" /s
>> W:\elish\fix.cmd echo echo ==== events dxgkrnl / pnp
>> W:\elish\fix.cmd echo wevtutil qe System /c:40 /rd:true /f:text /q:"*[System[Provider[@Name='Microsoft-Windows-DxgKrnl' or @Name='Microsoft-Windows-Kernel-PnP' or @Name='Display']]]"
>> W:\elish\fix.cmd echo wevtutil qe Microsoft-Windows-Kernel-PnP/Configuration /c:6 /rd:true /f:text
rem W1i: dxgkrnl writes "Adapter start failed ... status, reason" (event 549) to DxgKrnl-Admin.
>> W:\elish\fix.cmd echo echo ==== dxgkrnl admin / operational
>> W:\elish\fix.cmd echo wevtutil qe Microsoft-Windows-DxgKrnl-Admin /c:20 /rd:true /f:text
>> W:\elish\fix.cmd echo wevtutil qe Microsoft-Windows-DxgKrnl-Operational /c:30 /rd:true /f:text
rem W3f: first wait (at most 6 min) until the on-screen test in the user's session is done
rem (present-done.txt = 1), so the GPU is not shared by two processes.
if exist X:\elish\gpukmd\NO-TESTS >> W:\elish\fix.cmd echo goto skip_tests
>> W:\elish\fix.cmd echo echo ==== waiting for the on-screen test
>> W:\elish\fix.cmd echo set N=0
>> W:\elish\fix.cmd echo :wait_present
>> W:\elish\fix.cmd echo set D=0
>> W:\elish\fix.cmd echo if exist C:\elish\vk\present-done.txt set /p D=^<C:\elish\vk\present-done.txt
>> W:\elish\fix.cmd echo if "%%D%%"=="1" goto present_done
>> W:\elish\fix.cmd echo set /a N+=1
>> W:\elish\fix.cmd echo if %%N%% geq 48 goto present_done
>> W:\elish\fix.cmd echo ping -n 6 127.0.0.1 ^> nul
>> W:\elish\fix.cmd echo goto wait_present
>> W:\elish\fix.cmd echo :present_done
>> W:\elish\fix.cmd echo echo on-screen test done flag [%%D%%] after %%N%% polls
>> W:\elish\fix.cmd echo echo ==== eltest
rem W2b5: eltest runs in the background (with TDR off a lost completion leaves it waiting
rem forever); its output goes to C:\elish\eltest.log, printed after 60 s.
>> W:\elish\fix.cmd echo if exist C:\elish\eltest.exe start "" /b cmd /c "C:\elish\eltest.exe > C:\elish\eltest.log 2>&1"
rem W4c: wait for "eltest done" in its log (2 s steps, at most 60 s) instead of a fixed 60 s.
>> W:\elish\fix.cmd echo set N=0
>> W:\elish\fix.cmd echo :wait_eltest
>> W:\elish\fix.cmd echo findstr /c:"eltest done" C:\elish\eltest.log ^> nul 2^>^&1
>> W:\elish\fix.cmd echo if not errorlevel 1 goto eltest_done
>> W:\elish\fix.cmd echo set /a N+=1
>> W:\elish\fix.cmd echo if %%N%% geq 30 goto eltest_done
>> W:\elish\fix.cmd echo ping -n 3 127.0.0.1 ^> nul
>> W:\elish\fix.cmd echo goto wait_eltest
>> W:\elish\fix.cmd echo :eltest_done
>> W:\elish\fix.cmd echo type C:\elish\eltest.log
rem W3a: then the Vulkan test (turnip), also in the background (its waits time out after 4-5 s
rem each, so a stuck GPU does not hold the one-shot); both logs printed 60 s later.
>> W:\elish\fix.cmd echo echo ==== vktest
rem W3e: then the same test through the Vulkan loader, then vulkaninfo --summary (one after the
rem other, in one background cmd; the quotes keep > and & inside it).
>> W:\elish\fix.cmd echo if exist C:\elish\vk\vktest.exe start "" /b cmd /c "C:\elish\vk\vktest.exe > C:\elish\vktest.log 2>&1 & set VK_LOADER_DEBUG=error,warn,driver& C:\elish\vk\vktest.exe --loader > C:\elish\vktest-loader.log 2>&1 & C:\Windows\System32\vulkaninfo.exe --summary > C:\elish\vulkaninfo.log 2>&1 & > C:\elish\vk\chain-done.txt echo 1"
rem W4c: the chain writes 1 into chain-done.txt at its end; wait for it (2 s steps, at most 60 s).
>> W:\elish\fix.cmd echo set N=0
>> W:\elish\fix.cmd echo :wait_chain
>> W:\elish\fix.cmd echo set D=0
>> W:\elish\fix.cmd echo if exist C:\elish\vk\chain-done.txt set /p D=^<C:\elish\vk\chain-done.txt
>> W:\elish\fix.cmd echo if "%%D%%"=="1" goto chain_done
>> W:\elish\fix.cmd echo set /a N+=1
>> W:\elish\fix.cmd echo if %%N%% geq 30 goto chain_done
>> W:\elish\fix.cmd echo ping -n 3 127.0.0.1 ^> nul
>> W:\elish\fix.cmd echo goto wait_chain
>> W:\elish\fix.cmd echo :chain_done
>> W:\elish\fix.cmd echo echo vulkan test chain done flag [%%D%%] after %%N%% polls
>> W:\elish\fix.cmd echo echo ==== vktest log
>> W:\elish\fix.cmd echo type C:\elish\vktest.log
>> W:\elish\fix.cmd echo :skip_tests
>> W:\elish\fix.cmd echo echo ==== kmd log
>> W:\elish\fix.cmd echo type C:\Windows\elish-gpu-kmd.log
>> W:\elish\fix.cmd echo echo ==== fix done
> W:\elish\fixrun.cmd echo call C:\elish\fix.cmd ^> C:\elish\fix.log 2^>^&1
reg load HKLM\ESYS W:\Windows\System32\config\SYSTEM
set K=HKLM\ESYS\ControlSet001\Services\elishfix
reg add %K% /v Type /t REG_DWORD /d 16 /f
reg add %K% /v Start /t REG_DWORD /d 2 /f
reg add %K% /v ErrorControl /t REG_DWORD /d 0 /f
reg add %K% /v ImagePath /t REG_EXPAND_SZ /d "%%SystemRoot%%\System32\cmd.exe /c start /min C:\elish\fixrun.cmd" /f
reg add %K% /v ObjectName /t REG_SZ /d LocalSystem /f
rem W1g: dxgkrnl stops the adapter if the driver key has no UserModeDriverName (found in
rem the 22621 ARM64 dxgkrnl, DpiGetAdapterInfo).  The device was installed from the 0.1.2
rem INF, which has none: add it offline to the key that Enum\ROOT\DISPLAY\0000 Driver names.
set DRV=
for /f "tokens=3" %%A in ('reg query HKLM\ESYS\ControlSet001\Enum\ROOT\DISPLAY\0000 /v Driver') do set DRV=%%A
echo driver key [%DRV%]
rem D2b (2026-11-17): UserModeDriverName is indexed by runtime (KMTQAITYPE_UMDRIVERNAME with
rem KMTUMDVERSION: 0 = D3D9, 1 = D3D10, 2 = D3D11, 3 = D3D12).  With one entry the D3D11 runtime found
rem no UMD and returned DXGI_ERROR_UNSUPPORTED without loading anything (D2a run).  Three entries now;
rem no D3D12 entry (no D3D12 UMD yet).
rem D2b RUN (2026-11-17): with the D3D10/D3D11 entries the desktop no longer came up: LogonUI.exe
rem loaded elishumd.dll for this adapter and crashed (zink_set_vertex_buffers_internal, dummy user
rem vertex buffers).  D2c: three entries again, but elishumd.dll now refuses OpenAdapter unless the
rem process set ELISH_UMD=1 (system processes fall back to WARP as with the single entry).
rem To revert: /d elishumd.dll (single entry) - the D3D11 runtime then ignores the adapter.
if defined DRV reg add "HKLM\ESYS\ControlSet001\Control\Class\%DRV%" /v UserModeDriverName /t REG_MULTI_SZ /d "elishumd.dll\0elishumd.dll\0elishumd.dll" /f
if defined DRV reg add "HKLM\ESYS\ControlSet001\Control\Class\%DRV%" /v UserModeDriverNameWow /t REG_MULTI_SZ /d "elishumd.dll\0elishumd.dll\0elishumd.dll" /f
rem W2b6 (2026-11-16): "SoftGPUAdapter" = 1 makes dxgkrnl set its SoftGPU flag (FDO extension
rem +0xA84, read in DpiAddDevice); only then does DxgkCbSynchronizeExecution run the driver's
rem routine on a device with no interrupt (W2b2-W2b4: no completion ever reached dxgkrnl).
rem Written to the driver key and to the device key; which one dxgkrnl opens is not pinned.
if defined DRV reg add "HKLM\ESYS\ControlSet001\Control\Class\%DRV%" /v SoftGPUAdapter /t REG_DWORD /d 1 /f
reg add "HKLM\ESYS\ControlSet001\Enum\ROOT\DISPLAY\0000\Device Parameters" /v SoftGPUAdapter /t REG_DWORD /d 1 /f
reg query "HKLM\ESYS\ControlSet001\Enum\ROOT\DISPLAY\0000\Device Parameters"
if defined DRV reg query "HKLM\ESYS\ControlSet001\Control\Class\%DRV%"
reg query HKLM\ESYS\ControlSet001\Services\elishrgpu /v Start
reg query HKLM\ESYS\ControlSet001\Control\CrashControl
rem D1b (2026-11-20): display takeover switch, decided by the KMD package in the PE image.
rem  - package has the marker file D1B-DISPLAY-ON: elishrgpu reports the panel (registry
rem    Services\elishrgpu\Parameters\DisplayEnable = 1, read at driver load) and GPU0 (the Microsoft
rem    Basic Display Adapter, ACPI\VEN_QCOM&DEV_253A&SUBSYS_MTP08250&REV_0510\0) is disabled
rem    (ConfigFlags = 1, CONFIGFLAG_DISABLED) so Windows uses elishrgpu's display;
rem  - no marker (every normal install): DisplayEnable = 0 and GPU0 ConfigFlags = 0 (was 0x0, the
rem    started BasicDisplay).  So any install without the marker is also the revert.
rem Only the started instance REV_0510\0 is touched (REV_051F\0 is a disconnected phantom).
set "GPU0=HKLM\ESYS\ControlSet001\Enum\ACPI\VEN_QCOM&DEV_253A&SUBSYS_MTP08250&REV_0510\0"
echo GPU0 ConfigFlags before:
reg query "%GPU0%" /v ConfigFlags
if exist X:\elish\gpukmd\D1B-DISPLAY-ON goto d1b_on
reg add HKLM\ESYS\ControlSet001\Services\elishrgpu\Parameters /v DisplayEnable /t REG_DWORD /d 0 /f
reg query "%GPU0%" > nul 2>&1 && reg add "%GPU0%" /v ConfigFlags /t REG_DWORD /d 0 /f
echo D1B display OFF (render only, BasicDisplay on GPU0)
goto d1b_done
:d1b_on
reg add HKLM\ESYS\ControlSet001\Services\elishrgpu\Parameters /v DisplayEnable /t REG_DWORD /d 1 /f
reg query "%GPU0%" > nul 2>&1 && reg add "%GPU0%" /v ConfigFlags /t REG_DWORD /d 1 /f
echo D1B DISPLAY ON (elishrgpu takes the screen, GPU0 disabled)
:d1b_done
rem D1b-2a: UMD allow list (elishumd lets these exe names through its gate and traces their DDI
rem calls into C:\elish\umdgate.log).  Marker D1B-UMD-ALLOW holds the list on its first line,
rem e.g. dwm.exe.  No marker: the value is set to an empty string (nothing allowed) - never deleted.
set "UMDALLOW="
if exist X:\elish\gpukmd\D1B-UMD-ALLOW set /p UMDALLOW=<X:\elish\gpukmd\D1B-UMD-ALLOW
reg add HKLM\ESYS\ControlSet001\Services\elishrgpu\Parameters /v UmdAllow /t REG_SZ /d "%UMDALLOW%" /f
echo UMD allow list: [%UMDALLOW%]
reg query "%GPU0%" /v ConfigFlags
reg query HKLM\ESYS\ControlSet001\Services\elishrgpu\Parameters
reg unload HKLM\ESYS
echo w1d install staged
:end
fsutil volume dismount W:
fsutil volume dismount S:
echo step done > con
rem Unattended cycle: reboot to Android by itself (volumes already dismounted).  Old note:
rem wpeutil reboot bugchecked on this port; the bugcheck resets the SoC, which also gets
rem the tablet back to Android, so either way no long-press is needed.
rem 2026-11-15: wpeutil reboot removed.  It bugchecks WinPE and the tablet then stays on
rem the bluescreen (no watchdog in WinPE), so the user must long-press anyway.  The WinPE
rem BCD (BCD.v37) has no testsigning, so a test-signed PSCI reset driver will not load.
