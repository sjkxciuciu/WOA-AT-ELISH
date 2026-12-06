# gpuv2 check: wait for Android, temp-boot the UEFI, ask "getvar sosi", then
# "fastboot reboot" back to Android.  Only fastboot boot, nothing flashed.
param([string]$Uefi = '<ROOT>\outputs\uefi-usb-binding\gpuv2\boot-elish-gpuv2-8g.img')
$PT = '<ROOT>\work\android-tools\platform-tools'
function Fb([string[]]$a) { (cmd /c "`"$PT\fastboot.exe`" $($a -join ' ') 2>&1" | Out-String).Trim() }
for ($i = 0; $i -lt 180; $i++) {
    if ("$(& "$PT\adb.exe" shell getprop sys.boot_completed 2>$null)".Trim() -eq '1') { break }
    Start-Sleep 5
}
$d = "$(& "$PT\adb.exe" shell getprop ro.product.device 2>$null)".Trim()
if ($d -ne 'elish') { "android not ready (device=[$d])"; exit 1 }
& "$PT\adb.exe" reboot bootloader
Start-Sleep 12
for ($i = 0; $i -lt 30 -and -not (& "$PT\fastboot.exe" devices); $i++) { Start-Sleep 2 }
'boot: ' + (Fb @('boot', "`"$Uefi`"") | Select-String 'Finished|FAIL' | Select-Object -Last 1)
Start-Sleep 15
for ($i = 0; $i -lt 30; $i++) {
    if ((Fb @('getvar', 'version-bootloader')) -match 'elish-usb') { break }
    Start-Sleep 2
}
'version: ' + (Fb @('getvar', 'version-bootloader'))
'sosi: ' + (Fb @('getvar', 'sosi'))
Fb @('reboot') | Out-Null
'rebooted to Android'
