# D1b revert (2026-11-20): run jobs\d1b-off.cmd in WinPE - the screen goes back to the Microsoft
# Basic Display Adapter at the next Windows boot (elishrgpu DisplayEnable = 0, GPU0 enabled).
# Use after a black screen with the D1B-DISPLAY-ON package.  -FromFb: start from the stock
# fastboot (tablet left in fastboot) instead of Android.  A normal install without the marker
# file reverts the same way.
param([switch]$FromFb)
$r = '<ROOT>'
$tag = 'TAG-' + (Get-Random -Minimum 100000 -Maximum 999999)
$tmp = Join-Path $env:TEMP 'elish-job-d1b-off.cmd'
$body = "echo ==== $tag ====`r`n" + ((Get-Content -Raw "$r\work\dualboot\agent\jobs\d1b-off.cmd") -replace "`r?`n", "`r`n")
[IO.File]::WriteAllText($tmp, $body, [Text.Encoding]::ASCII)
"tag $tag"
Set-Location "$r\work\dualboot\agent"
if ($FromFb) { powershell -NoProfile -ExecutionPolicy Bypass -File .\pe-fast.ps1 -Run $tmp -FromFb }
else { powershell -NoProfile -ExecutionPolicy Bypass -File .\pe-fast.ps1 -Run $tmp }
"d1b-off rc $LASTEXITCODE"
