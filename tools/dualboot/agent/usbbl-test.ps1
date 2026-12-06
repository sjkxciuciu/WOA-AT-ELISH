# usbv1 morning test (USB host + brightness).  Only fastboot boot, nothing
# flashed.  Phase 1 (default): agent WinPE (v169) installs elishbl + the app,
# then Windows boots with UEFI usbv1.  Phase 2 (-Read): after the user tried
# brightness and a USB stick, read the results back (WinPE booted from usbv1).
param([switch]$Read)
$Root = '<ROOT>'
$Usb  = "$Root\outputs\uefi-usb-binding\usbv1\boot-elish-usbv1-8g.img"
$Img  = 'D:\win11arm\work22h2\ramdisk-winpe-22621-agent-kona.img'
Set-Location "$Root\work\dualboot\agent"
if (-not $Read) {
    Write-Host '== usbv1 phase 1: install backlight driver, then Windows with usbv1 ==' -ForegroundColor Cyan
    Write-Host 'Tablet in Android with USB debugging.  At "agent finished": hold power 10-15 s (cable connected).' -ForegroundColor Yellow
    & powershell -ExecutionPolicy Bypass -File .\elish-agent.ps1 -Run jobs\usbbl-install.cmd -Img $Img `
        -Windows -WinUefi $Usb -Out "$Root\outputs\windows-port\usbbl-install.txt"
} else {
    Write-Host '== usbv1 phase 2: read results ==' -ForegroundColor Cyan
    Write-Host 'Hold power 10-15 s to leave Windows; at "agent finished" hold power again.' -ForegroundColor Yellow
    & powershell -ExecutionPolicy Bypass -File .\elish-agent.ps1 -Run jobs\usbbl-read.cmd -Img $Img `
        -Uefi $Usb -Out "$Root\outputs\windows-port\usbbl-read.txt"
}
