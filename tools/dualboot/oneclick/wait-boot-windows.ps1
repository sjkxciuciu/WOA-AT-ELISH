# Wait for the tablet (Android or stock fastboot), boot the UEFI, check the
# install marker on the esp, then boot Windows.  Nothing is flashed.
param([string]$Img = 'D:\win11arm\elish-oneclick\uefi\boot-elish-v170-8g.img')
$PT = '<ROOT>\work\android-tools\platform-tools'
$Fb = "$PT\fastboot.exe"
function Run([string]$a) { (cmd /c "`"$Fb`" $a 2>&1" | Out-String).Trim() }
function Bl { $o = Run 'getvar version-bootloader'; if ($o -match 'version-bootloader:[ \t]*(\S*)') { $matches[1] } else { '' } }
function Wait-Mode([string]$want, [int]$sec) {
    for ($i = 0; $i -lt $sec / 2; $i++) {
        if ($want -eq 'stock' -and "$(& "$PT\adb.exe" shell getprop sys.boot_completed 2>$null)".Trim() -eq '1') {
            & "$PT\adb.exe" reboot bootloader
            Start-Sleep 10
        }
        if ((cmd /c "`"$Fb`" devices 2>&1") -match 'fastboot') {
            if (($want -eq 'uefi') -eq ((Bl) -like 'elish-usb-*')) { return $true }
        }
        Start-Sleep 2
    }
    $false
}
if (-not (Wait-Mode 'stock' 560)) { 'no stock fastboot'; exit 1 }
if ((Run 'getvar product') -notmatch 'product:\s*elish') { 'not elish'; exit 1 }
Run 'getvar partition-size:esp'
Run 'getvar partition-size:win'
Run "boot `"$Img`""
Start-Sleep 12
if (-not (Wait-Mode 'uefi' 60)) { 'UEFI did not come up'; exit 1 }
$o = Join-Path $env:TEMP 'elish-result-final.txt'
if (Test-Path $o) { [IO.File]::Delete($o) }
Run "get_staged `"$o`""
if (Test-Path $o) { 'result: ' + (Get-Content $o -Raw) }
Run 'getvar boot-esp'
Start-Sleep 20
'fastboot after 20 s: [' + ((cmd /c "`"$Fb`" devices 2>&1" | Out-String).Trim()) + ']'
