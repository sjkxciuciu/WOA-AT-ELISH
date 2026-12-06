# PC side of the agent WinPE: send a run.cmd, let the tablet run it in WinPE
# (it reboots to Android by itself), then read S:\elish\result.txt back and
# return the tablet to Android.  Only "fastboot boot" (temporary), no flashing.
#   -Run <job.cmd>   send and run a job;  -Fetch  only read the last result.
#   -Windows  after reading the result, start Windows instead of Android.
#   -Img <ramdisk>    agent ramdisk (default: the plain agent image)
#   -WinUefi <img>    UEFI used for the final boot-esp (default: v169)
#   -Uefi <img>       UEFI for staging and the agent WinPE (default: v169)
param([string]$Run, [string]$Out, [switch]$Fetch, [switch]$Windows,
      [string]$Img = 'D:\win11arm\work22h2\ramdisk-winpe-22621-agent.img', [string]$WinUefi, [string]$Pick, [string]$Pick2,
      [string]$Uefi = '<ROOT>\outputs\uefi-usb-binding\v169\boot-elish-v169.img')
# Not 'Stop': adb prints "no devices" to stderr while the tablet is in WinPE.
$ErrorActionPreference = 'Continue'
$Root = '<ROOT>'
$PT   = "$Root\work\android-tools\platform-tools"
if (-not $Out) { $Out = "$Root\outputs\windows-port\agent-$(Get-Date -Format yyyyMMdd-HHmmss).txt" }

function Fb([string[]]$a) { (cmd /c "`"$PT\fastboot.exe`" $($a -join ' ') 2>&1" | Out-String).Trim() }
function Wait-Android([int]$sec) {
    for ($i = 0; $i -lt $sec / 5; $i++) {
        if ("$(& "$PT\adb.exe" shell getprop sys.boot_completed 2>$null)".Trim() -eq '1') { return $true }
        Start-Sleep 5
    }
    return $false
}
function To-Uefi {
    $ok = Wait-Android 900
    $d = "$(& "$PT\adb.exe" shell getprop ro.product.device 2>$null)".Trim()
    if (-not $ok -or $d -ne 'elish') { throw "android not ready (device=[$d])" }
    & "$PT\adb.exe" reboot bootloader
    Start-Sleep 12
    for ($i = 0; $i -lt 30 -and -not (& "$PT\fastboot.exe" devices); $i++) { Start-Sleep 2 }
    "boot uefi: " + (Fb @('boot', "`"$Uefi`"") | Select-String 'Finished|FAIL' | Select-Object -Last 1)
    Start-Sleep 15
    for ($i = 0; $i -lt 30 -and -not (& "$PT\fastboot.exe" devices); $i++) { Start-Sleep 2 }
}

if (-not $Fetch) {
$tmp = Join-Path $env:TEMP 'elish-run.cmd'
[IO.File]::WriteAllText($tmp, ((Get-Content -Raw $Run) -replace "`r?`n", "`r`n"), [Text.Encoding]::ASCII)

To-Uefi
"stage run.cmd: " + (Fb @('stage', "`"$tmp`"") | Select-Object -Last 1)
$r = Fb @('getvar', 'put-run'); "put-run: $r"
if ($r -match 'FAIL') { Fb @('reboot') | Out-Null; throw 'put-run failed' }
"stage agent: " + (Fb @('stage', "`"$Img`"") | Select-String 'Finished|FAIL' | Select-Object -Last 1)
Fb @('getvar', 'ramdisk') | Out-Null
'agent WinPE running; waiting for it to reboot to Android...'
Start-Sleep 60
}
if (-not (Wait-Android 900)) { throw 'tablet did not come back to Android in 15 min' }

if ($Windows -and $WinUefi) { $Uefi = $WinUefi }
To-Uefi
Fb @('get_staged', "`"$Out`"") | Select-Object -Last 1
# gpuv3+: also fetch another esp file the job left in \elish (e.g. a dump).
if ($Pick) {
    'pick: ' + (Fb @('getvar', "pick:$Pick") | Select-Object -Last 1)
    Fb @('get_staged', "`"$Out.$Pick`"") | Select-Object -Last 1
}
# D1b-6i: a second esp file in the same UEFI session.
if ($Pick2) {
    'pick2: ' + (Fb @('getvar', "pick:$Pick2") | Select-Object -Last 1)
    Fb @('get_staged', "`"$Out.$Pick2`"") | Select-Object -Last 1
}
# The UEFI waits for boot-esp before it starts Windows.
if ($Windows) { 'boot-esp: ' + (Fb @('getvar', 'boot-esp') | Select-Object -Last 1) }
else { Fb @('reboot') | Out-Null }
"result: $Out ($((Get-Item $Out).Length) bytes)"
