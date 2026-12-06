# WinPE stored on the esp (UEFI gpuv13): boot the UEFI, optionally store the
# image, send a job, boot the stored WinPE.  No partition is flashed.
#   pe-fast.ps1 -Store -Run jobs\gpu7-1cpu.cmd
#   pe-fast.ps1 -Run jobs\kona-read.cmd
param([string]$Run, [switch]$Store, [switch]$FromFb)  # -FromFb: tablet already in the stock fastboot, skip Android
$ErrorActionPreference = 'Continue'
$Root = '<ROOT>'
$PT = "$Root\work\android-tools\platform-tools"
$Fb = "$PT\fastboot.exe"
# Small DSDT: WinPE hangs on the full one (gpuv11 and gpuv13 alike).
$Uefi = "$Root\outputs\uefi-usb-binding\pe14\boot-elish-pe14-8g.img"
$Img = 'D:\win11arm\work22h2\ramdisk-winpe-22621-pe-small.img'
function Run-Fb([string]$a) { (cmd /c "`"$Fb`" $a 2>&1" | Out-String).Trim() }
function Is-Uefi { (Run-Fb 'getvar version-bootloader') -match 'version-bootloader:[ \t]*elish-usb' }
if (-not $FromFb) {
for ($i = 0; $i -lt 120 -and "$(& "$PT\adb.exe" shell getprop sys.boot_completed 2>$null)".Trim() -ne '1'; $i++) { Start-Sleep 5 }
if ("$(& "$PT\adb.exe" shell getprop ro.product.device 2>$null)".Trim() -ne 'elish') { throw 'tablet not in Android' }
& "$PT\adb.exe" reboot bootloader
Start-Sleep 3   # 2026-12-01 speed: was 12; the "fastboot devices" poll below waits for the bootloader
}
for ($i = 0; $i -lt 30 -and -not (& $Fb devices); $i++) { Start-Sleep 2 }
"boot uefi: " + (Run-Fb "boot `"$Uefi`"" | Select-String 'Finished|FAIL' | Select-Object -Last 1)
Start-Sleep 14
for ($i = 0; $i -lt 30 -and -not (Is-Uefi); $i++) { Start-Sleep 2 }
if (-not (Is-Uefi)) { throw 'UEFI did not come up' }
$want = (Get-Item $Img).Length
if ($Store) {
    "stage pe: " + (Run-Fb "stage `"$Img`"" | Select-String 'Finished|FAIL' | Select-Object -Last 1)
    'put-pe: ' + (Run-Fb 'getvar put-pe')
    for ($i = 0; $i -lt 60; $i++) {
        Start-Sleep 5
        $s = Run-Fb 'getvar pe-size'
        if ($s -match "pe-size:\s*$want") { break }
    }
    "pe-size: $s (want $want)"
}
$s = Run-Fb 'getvar pe-size'
if ($s -notmatch "pe-size:\s*$want") { Run-Fb 'reboot' | Out-Null; throw "stored image size wrong: $s" }
$tmp = Join-Path $env:TEMP 'elish-run.cmd'
[IO.File]::WriteAllText($tmp, ((Get-Content -Raw $Run) -replace "`r?`n", "`r`n"), [Text.Encoding]::ASCII)
"stage run: " + (Run-Fb "stage `"$tmp`"" | Select-Object -Last 1)
$r = Run-Fb 'getvar put-run'; "put-run: $r"
if ($r -match 'FAIL') { Run-Fb 'reboot' | Out-Null; throw 'put-run failed' }
'boot-pe: ' + (Run-Fb 'getvar boot-pe')
'WinPE booting from the esp'
