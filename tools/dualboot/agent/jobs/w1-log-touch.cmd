rem D1b-3k (2026-11-21): touch diagnostics (touch-read.cmd) + the W1 logs (w1-log.cmd) in one WinPE trip.
rem D1b-4c: the logon display switch result (elish-display.cmd).
echo ==== display switch log
if exist W:\Users\Public\elish-display.log type W:\Users\Public\elish-display.log
echo ==== umdgate rotation at install (D1b-4f)
if exist W:\elish\rotate.txt type W:\elish\rotate.txt
dir W:\elish\umdgate*.log
echo ==== Wi-Fi W1 diagnostics
dir W:\elish\wifi
if exist W:\elish\wifi-w1.log type W:\elish\wifi-w1.log
if exist W:\elish\wifi\elishbt-start-before.txt type W:\elish\wifi\elishbt-start-before.txt
dir W:\Windows\System32\drivers\bdwlan.*
rem W10: which firmware is really in place (Huawei wlanfw20.mbn 3,650,000 B, Atheros 1769 3,510,288 B)
dir W:\Windows\System32\drivers\wlanfw* W:\Windows\System32\drivers\m3*
rem W11: cold-boot calibration output, if the driver saves it
dir W:\Windows\System32\drivers\wlfw_cal*
echo ==== G1 x64 tests (games path)
dir W:\elish\vk64\g1-*.txt
if exist W:\elish\g1-reg.log type W:\elish\g1-reg.log
if exist W:\elish\g1-sysd3d11test.log type W:\elish\g1-sysd3d11test.log
if exist W:\elish\g1-vktest.log type W:\elish\g1-vktest.log
if exist W:\elish\g1-d3d11test.log type W:\elish\g1-d3d11test.log
if exist W:\elish\g1-d3d12test.log type W:\elish\g1-d3d12test.log
for %%F in (W:\elish\dxvk-log64\*.log) do (echo ---- %%F & type "%%F")
echo ==== touch diagnostics
rem Read-only: nt36xxx diagnostics of the last Windows boot (Elish* values),
rem the touch driver binding and the HID child devices.
reg load HKLM\ESYS W:\Windows\System32\config\SYSTEM
reg query "HKLM\ESYS\ControlSet001\Enum\ACPI\NTTS3652\1"
reg query "HKLM\ESYS\ControlSet001\Enum\ACPI\NTTS3652\1\Device Parameters"
reg query "HKLM\ESYS\ControlSet001\Enum\HID" /s /f NTTS3652 /k
reg query "HKLM\ESYS\ControlSet001\Services\nt36xxx"
reg unload HKLM\ESYS
dir W:\Windows\System32\drivers\nt36xxx.sys W:\Windows\System32\drivers\novatek_ts_fw.bin
echo ==== w1 logs
rem W1 logs in one file, S:\elish\w1log.txt (for "getvar pick:w1log.txt"): the elishgpu KMD
rem log, the one-shot install log (pnputil output, device state) and the PEP/GMU log.  Each
rem part is copied byte for byte; a missing file becomes an empty part.
if exist W:\Windows\elish-gpu-kmd.log (copy /y /b W:\Windows\elish-gpu-kmd.log S:\elish\p1.bin) else (type nul > S:\elish\p1.bin)
if exist W:\elish\fix.log (copy /y /b W:\elish\fix.log S:\elish\p2.bin) else (type nul > S:\elish\p2.bin)
rem W2c: the KMD alternates between two log files; the second one goes in as part 7.
if exist W:\Windows\elish-gpu-kmd-b.log (copy /y /b W:\Windows\elish-gpu-kmd-b.log S:\elish\p7.bin) else (type nul > S:\elish\p7.bin)
> S:\elish\m7.bin echo ===== elish-gpu-kmd-b.log (other copy) =====
rem W3b: the whole vktest log (the one-shot only prints it 60 s after the start; vktest's
rem watchdog keeps writing up to 200 s), plus the previous run's copy saved at install.
if exist W:\elish\vktest.log (copy /y /b W:\elish\vktest.log S:\elish\p8.bin) else (type nul > S:\elish\p8.bin)
> S:\elish\m8.bin echo ===== vktest.log (final) =====
rem W3e: vktest through the Vulkan loader, and vulkaninfo --summary.
if exist W:\elish\vktest-loader.log (copy /y /b W:\elish\vktest-loader.log S:\elish\p9.bin) else (type nul > S:\elish\p9.bin)
> S:\elish\m9.bin echo ===== vktest-loader.log =====
if exist W:\elish\vulkaninfo.log (copy /y /b W:\elish\vulkaninfo.log S:\elish\pa.bin) else (type nul > S:\elish\pa.bin)
> S:\elish\ma.bin echo ===== vulkaninfo.log =====
rem W3f: on-screen tests run from the user's Startup folder.
if exist W:\elish\vkpresent.log (copy /y /b W:\elish\vkpresent.log S:\elish\pb.bin) else (type nul > S:\elish\pb.bin)
> S:\elish\mb.bin echo ===== vkpresent.log =====
if exist W:\elish\vkcube.log (copy /y /b W:\elish\vkcube.log S:\elish\pc.bin) else (type nul > S:\elish\pc.bin)
> S:\elish\mc.bin echo ===== vkcube.log =====
if exist W:\elish\vk\present-pending.txt (copy /y /b W:\elish\vk\present-pending.txt S:\elish\pd.bin) else (type nul > S:\elish\pd.bin)
> S:\elish\md.bin echo ===== present-pending.txt (0 = launcher ran) =====
rem W4a: D3D11 test and DXVK's own logs.
if exist W:\elish\d3d11test.log (copy /y /b W:\elish\d3d11test.log S:\elish\pe.bin) else (type nul > S:\elish\pe.bin)
> S:\elish\me.bin echo ===== d3d11test.log =====
if exist W:\elish\dxvk-log\d3d11test_d3d11.log (copy /y /b W:\elish\dxvk-log\d3d11test_d3d11.log S:\elish\pf.bin) else (type nul > S:\elish\pf.bin)
> S:\elish\mf.bin echo ===== dxvk d3d11test_d3d11.log =====
if exist W:\elish\dxvk-log\d3d11test_dxgi.log (copy /y /b W:\elish\dxvk-log\d3d11test_dxgi.log S:\elish\pg.bin) else (type nul > S:\elish\pg.bin)
> S:\elish\mg.bin echo ===== dxvk d3d11test_dxgi.log =====
if exist W:\elish\vulkaninfo-user.log (copy /y /b W:\elish\vulkaninfo-user.log S:\elish\ph.bin) else (type nul > S:\elish\ph.bin)
> S:\elish\mh.bin echo ===== vulkaninfo-user.log (user session) =====
rem W4d: touch froze during the W4c run - the last 60 critical/error/warning events of the
rem System log (offline), e.g. HID / I2C / SPI / touch driver or device problems.
wevtutil qe W:\Windows\System32\winevt\Logs\System.evtx /lf:true /c:60 /rd:true /f:text /q:"*[System[(Level=1 or Level=2 or Level=3)]]" > S:\elish\pi.bin 2>&1
> S:\elish\mi.bin echo ===== System log: last 60 errors/warnings =====
rem W5a: D3D12 test (vkd3d-proton log lines go to its stderr, so into the same file) + DXVK dxgi log.
if exist W:\elish\d3d12test.log (copy /y /b W:\elish\d3d12test.log S:\elish\pj.bin) else (type nul > S:\elish\pj.bin)
> S:\elish\mj.bin echo ===== d3d12test.log =====
if exist W:\elish\dxvk-log\d3d12test_dxgi.log (copy /y /b W:\elish\dxvk-log\d3d12test_dxgi.log S:\elish\pk.bin) else (type nul > S:\elish\pk.bin)
> S:\elish\mk.bin echo ===== dxvk d3d12test_dxgi.log =====
rem D2a: system D3D11 through elishumd.dll.
if exist W:\elish\sysd3d11test.log (copy /y /b W:\elish\sysd3d11test.log S:\elish\pl.bin) else (type nul > S:\elish\pl.bin)
> S:\elish\ml.bin echo ===== sysd3d11test.log (system d3d11 + elishumd) =====
rem D2k: cross-process GPU memory sharing test.
if exist W:\elish\vksharetest.log (copy /y /b W:\elish\vksharetest.log S:\elish\pn.bin) else (type nul > S:\elish\pn.bin)
> S:\elish\mn.bin echo ===== vksharetest.log (D2k cross-process sharing) =====
rem D1b-0b: elishumd's OpenAdapter gate lines written straight to a file (who opens the adapter).
if exist W:\elish\umdgate.log (copy /y /b W:\elish\umdgate.log S:\elish\po.bin) else (type nul > S:\elish\po.bin)
> S:\elish\mo.bin echo ===== umdgate.log (elishumd OpenAdapter gate) =====
rem D1b-3b: boot-time device-creation probes (elishfix service, SYSTEM).
type nul > S:\elish\pp.bin
if exist W:\elish\probe-boot.log copy /y /b S:\elish\pp.bin + W:\elish\probe-boot.log S:\elish\pp.bin
if exist W:\elish\probe-boot2.log copy /y /b S:\elish\pp.bin + W:\elish\probe-boot2.log S:\elish\pp.bin
> S:\elish\mp.bin echo ===== probe-boot.log + probe-boot2.log (sysd3d11test --probe at boot) =====
rem D2b: the desktop did not come up - application crash / hang records (Application Error 1000,
rem Application Hang 1002, WER 1001) from the offline Application log: process + faulting module.
wevtutil qe W:\Windows\System32\winevt\Logs\Application.evtx /lf:true /c:40 /rd:true /f:text /q:"*[System[(EventID=1000 or EventID=1001 or EventID=1002)]]" > S:\elish\pm.bin 2>&1
> S:\elish\mm.bin echo ===== Application log: crashes / hangs (1000/1001/1002) =====
if exist W:\Windows\elish-gmu.log (copy /y /b W:\Windows\elish-gmu.log S:\elish\p3.bin) else (type nul > S:\elish\p3.bin)
rem 2026-11-15 W1k: crash records from the offline System log (Kernel-Power 41 carries the
rem bugcheck code even without a dump; 1001 BugCheck; 6008 unexpected shutdown).
wevtutil qe W:\Windows\System32\winevt\Logs\System.evtx /lf:true /c:4 /rd:true /f:xml /q:"*[System[(EventID=41 or EventID=1001)]]" > S:\elish\p4.bin 2>&1
rem W1l: crash-dump header at the start of pagefile.sys (now, and as saved by the install job).
>> S:\elish\p4.bin echo ---- pagefile head now
if exist X:\elish\tools\headgrab.exe X:\elish\tools\headgrab.exe W:\pagefile.sys 256 >> S:\elish\p4.bin 2>&1
rem 2026-11-16: which dxgkrnl/dxgmms2 the tablet runs (bugcheck 0x119 p1 0x600 is not in the
rem 22621 install.wim copies analysed offline: 1042280 / 4584280 bytes).
>> S:\elish\p4.bin echo ---- graphics kernel files on the tablet
dir W:\Windows\System32\drivers\dxgmms2.sys W:\Windows\System32\drivers\dxgkrnl.sys W:\Windows\System32\drivers\watchdog.sys >> S:\elish\p4.bin 2>&1
certutil -hashfile W:\Windows\System32\drivers\dxgmms2.sys SHA256 >> S:\elish\p4.bin 2>&1
certutil -hashfile W:\Windows\System32\drivers\dxgkrnl.sys SHA256 >> S:\elish\p4.bin 2>&1
>> S:\elish\p4.bin echo ---- pagefile head saved at install
if exist W:\elish\pfhead.txt type W:\elish\pfhead.txt >> S:\elish\p4.bin
rem 2026-11-16 W2b3: the previous run's logs, as the install job saved them before installing.
if exist W:\elish\kmd-w1c.log (copy /y /b W:\elish\kmd-w1c.log S:\elish\p5.bin) else (type nul > S:\elish\p5.bin)
if exist W:\elish\fix-w1c.log (copy /y /b W:\elish\fix-w1c.log S:\elish\p6.bin) else (type nul > S:\elish\p6.bin)
> S:\elish\m5.bin echo ===== previous run: elish-gpu-kmd.log (saved at install) =====
> S:\elish\m6.bin echo ===== previous run: fix.log (saved at install) =====
> S:\elish\m1.bin echo ===== elish-gpu-kmd.log =====
> S:\elish\m2.bin echo ===== fix.log =====
> S:\elish\m3.bin echo ===== elish-gmu.log =====
> S:\elish\m4.bin echo ===== crash events =====
copy /y /b S:\elish\m1.bin + S:\elish\p1.bin + S:\elish\m2.bin + S:\elish\p2.bin + S:\elish\m4.bin + S:\elish\p4.bin + S:\elish\m3.bin + S:\elish\p3.bin + S:\elish\m5.bin + S:\elish\p5.bin + S:\elish\m6.bin + S:\elish\p6.bin + S:\elish\m7.bin + S:\elish\p7.bin + S:\elish\m8.bin + S:\elish\p8.bin + S:\elish\m9.bin + S:\elish\p9.bin + S:\elish\ma.bin + S:\elish\pa.bin + S:\elish\mb.bin + S:\elish\pb.bin + S:\elish\mc.bin + S:\elish\pc.bin + S:\elish\md.bin + S:\elish\pd.bin + S:\elish\me.bin + S:\elish\pe.bin + S:\elish\mf.bin + S:\elish\pf.bin + S:\elish\mg.bin + S:\elish\pg.bin + S:\elish\mh.bin + S:\elish\ph.bin + S:\elish\mi.bin + S:\elish\pi.bin + S:\elish\mj.bin + S:\elish\pj.bin + S:\elish\mk.bin + S:\elish\pk.bin + S:\elish\ml.bin + S:\elish\pl.bin + S:\elish\mn.bin + S:\elish\pn.bin + S:\elish\mo.bin + S:\elish\po.bin + S:\elish\mp.bin + S:\elish\pp.bin + S:\elish\mm.bin + S:\elish\pm.bin S:\elish\w1log.txt
dir S:\elish\w1log.txt W:\Windows\elish-gpu-kmd.log W:\elish\fix.log
reg load HKLM\ESYS W:\Windows\System32\config\SYSTEM
reg query HKLM\ESYS\ControlSet001\Services\elishgpu
reg query HKLM\ESYS\ControlSet001\Services\elishrgpu
rem D1b: display switch state (DisplayEnable; GPU0 = BasicDisplay ConfigFlags, 1 = disabled).
reg query HKLM\ESYS\ControlSet001\Services\elishrgpu\Parameters
reg query "HKLM\ESYS\ControlSet001\Enum\ACPI\VEN_QCOM&DEV_253A&SUBSYS_MTP08250&REV_0510\0" /v ConfigFlags
reg query HKLM\ESYS\ControlSet001\Enum\ROOT /s /f ELISHGPU /k
reg query HKLM\ESYS\ControlSet001\Enum\ACPI /s /f QCOM253A /k
reg unload HKLM\ESYS
dir W:\Windows\Minidump
rem D1b-6i: window GDI surface dumps from elishumd (half-size BMPs), all in one file for "pick:gdidump.bin".
echo ==== gdi dumps
dir W:\Users\Public\elish-gdidump-*.bmp
type nul > S:\elish\gdidump.bin
rem Wi-Fi W2b: qcwlan debug ETL files FIRST (the upload stops at 32 MB) (strings are readable) appended to gdidump.bin, names echoed
dir W:\Windows\System32\LogFiles\WMI\ElishQcwlan.etl*
for %%f in (W:\Windows\System32\LogFiles\WMI\ElishQcwlan.etl*) do (
  echo gdidump + %%~nxf %%~zf
  copy /y /b S:\elish\gdidump.bin + "%%f" S:\elish\gdidump.bin >nul
)
rem D1b-6n: old GDI dumps are only listed now; the DWM/app frame dumps (elish-frame-*.bmp) are collected.
echo ==== frame dumps
dir W:\Users\Public\elish-frame-*.bmp W:\Users\Public\elish-roll-*.*
rem D1b-6o: rolling dumps (fixed names, newest 4 slots) win; else the D1b-6n one-shot dumps.
if exist W:\Users\Public\elish-roll-index.txt type W:\Users\Public\elish-roll-index.txt
rem D1b-6u: dwm's draws of each dumped frame (C:\Users\Public\elish-roll-s<slot>-draws.txt), slot by slot.
for %%s in (0 1 2 3) do if exist W:\Users\Public\elish-roll-s%%s-draws.txt (
  echo ==== draws slot %%s
  type W:\Users\Public\elish-roll-s%%s-draws.txt
)
rem D1b-6x: up to 4 short bursts (elish-b6x-*; old 6v/6w elish-burst-* files are only listed).
echo ==== burst
dir W:\Users\Public\elish-b6x-*.*
if exist W:\Users\Public\elish-b6x-index.txt type W:\Users\Public\elish-b6x-index.txt
for %%f in (W:\Users\Public\elish-b6x-b*-draws.txt) do (
  echo ==== burst draws %%~nxf
  type "%%f"
)
rem D1b-6x: turnip's layout log of every shared / >= 1000x1000 image, one file per process.
echo ==== tu layout
dir W:\Users\Public\elish-tu-layout-*.txt
for %%f in (W:\Users\Public\elish-tu-layout-*.txt) do (
  echo ==== tu layout %%~nxf
  type "%%f"
)
rem D1b-6v: only the dwm slots (old 6u app BMPs stay on disk, not collected); each appended name is echoed.
if exist W:\Users\Public\elish-roll-s0-dwm.bmp (
  for %%f in (W:\Users\Public\elish-roll-s?-dwm.bmp W:\Users\Public\elish-b6x-*.bmp) do (
    echo gdidump + %%~nxf %%~zf
    copy /y /b S:\elish\gdidump.bin + "%%f" S:\elish\gdidump.bin >nul
  )
) else (
  for %%f in (W:\Users\Public\elish-frame-*.bmp) do copy /y /b S:\elish\gdidump.bin + "%%f" S:\elish\gdidump.bin >nul
)
rem D1b-6k: dwmcmp result + its failing-scene BMPs (C:\elish\umd\*.bmp, names listed by the dir).
echo ==== dwmcmp
if exist W:\elish\dwmcmp.log type W:\elish\dwmcmp.log
dir W:\elish\umd\*.bmp
for %%f in (W:\elish\umd\*.bmp) do copy /y /b S:\elish\gdidump.bin + "%%f" S:\elish\gdidump.bin >nul
dir S:\elish\gdidump.bin
fsutil volume dismount S:
echo step done > con
rem Unattended cycle: reboot to Android by itself (volumes already dismounted).  Old note:
rem wpeutil reboot bugchecked on this port; the bugcheck resets the SoC, which also gets
rem the tablet back to Android, so either way no long-press is needed.
rem 2026-11-15: wpeutil reboot removed.  It bugchecks WinPE and the tablet then stays on
rem the bluescreen (no watchdog in WinPE), so the user must long-press anyway.  The WinPE
rem BCD (BCD.v37) has no testsigning, so a test-signed PSCI reset driver will not load.
