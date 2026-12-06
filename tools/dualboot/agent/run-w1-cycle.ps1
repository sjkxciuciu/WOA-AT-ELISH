# One "刷入" = one unattended cycle: install job in WinPE (run-w1-install.ps1), wait until
# WinPE has rebooted the tablet to Android by itself, then boot gpuv21 and send
# "getvar boot-esp" (retried: the first try often hits the USB re-enumeration).
# The GMU still starts cold: the user leaves Windows with a long-press power off, not a
# restart.  WinPE does not touch the GPU, so no power off is needed after the install.
param([string]$Img = '')
$r = '<ROOT>'
$PT = "$r\work\android-tools\platform-tools"
# 2026-12-01: -Img picks the UEFI for the final Windows boot (default gpuv21).
if (-not $Img) { $Img = "$r\outputs\uefi-usb-binding\gpuv21\boot-elish-gpuv21-8g.img" }
"final boot image: $Img"

$io = & "$r\work\dualboot\agent\run-w1-install.ps1"
$io | Select-Object -Last 3
if ($io -match 'PE IMAGE BAD') { 'install skipped: PE image bad (tablet left in Android)'; exit 1 }
"install done $(Get-Date -Format HH:mm:ss); waiting for Android"
Start-Sleep 30   # 2026-12-01 speed: was 60; the adb poll below waits for Android anyway
$ok = $false
for ($i = 0; $i -lt 90; $i++) {
    if ("$(& "$PT\adb.exe" shell getprop sys.boot_completed 2>$null)".Trim() -eq '1') { $ok = $true; break }
    Start-Sleep 5
}
if (-not $ok) { 'ANDROID NOT BACK after ~8.5 min: long-press power, boot Android, then boot gpuv21 by hand'; exit 1 }
"android back $(Get-Date -Format HH:mm:ss)"
Start-Sleep 10   # 2026-12-01 speed: was 20
& "$PT\adb.exe" reboot bootloader
Start-Sleep 3    # 2026-12-01 speed: was 12; the "fastboot devices" poll below waits
for ($i = 0; $i -lt 30 -and -not (& "$PT\fastboot.exe" devices); $i++) { Start-Sleep 2 }
& "$PT\fastboot.exe" boot $Img 2>&1 | ForEach-Object { "$_" } | Select-Object -Last 1
Start-Sleep 4
for ($i = 0; $i -lt 5; $i++) {
    $v = (& "$PT\fastboot.exe" getvar boot-esp 2>&1 | Out-String)
    if ($v -match 'boot-esp:' -and $v -notmatch 'FAILED') { 'boot-esp OK'; break }
    Start-Sleep 2
}
"gpuv21 booting $(Get-Date -Format HH:mm:ss)"
