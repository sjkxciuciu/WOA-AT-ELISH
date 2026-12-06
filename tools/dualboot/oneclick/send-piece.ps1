# Resend one piece of pro.esd without touching the partition table: wait for the
# stock fastboot, boot the UEFI and run oneclick<Piece>.img with R=2 (R=1 would
# reformat; every other round only checks the GPT, then copies its piece).
param([int]$Piece, [int]$AndroidGiB = 100, [string]$Country = 'ES')
$Fb = '<ROOT>\work\android-tools\platform-tools\fastboot.exe'
$Pkg = 'D:\win11arm\elish-oneclick'
function Run([string]$a) { (cmd /c "`"$Fb`" $a 2>&1" | Out-String).Trim() }
function Bl { $o = Run 'getvar version-bootloader'; if ($o -match 'version-bootloader:[ \t]*(\S*)') { $matches[1] } else { '' } }
function Wait-Mode([string]$want, [int]$sec) {
    for ($i = 0; $i -lt $sec / 2; $i++) {
        if ((cmd /c "`"$Fb`" devices 2>&1") -match 'fastboot') {
            $isUefi = (Bl) -like 'elish-usb-*'
            if (($want -eq 'uefi') -eq $isUefi) { return $true }
        }
        Start-Sleep 2
    }
    $false
}
if (-not (Wait-Mode 'stock' 560)) { 'no stock fastboot'; exit 1 }
if ((Run 'getvar product') -notmatch 'product:\s*elish') { 'not elish'; exit 1 }
$u = Run "boot `"$Pkg\uefi\boot-elish-v170-8g.img`""; $u
if ($u -notmatch 'OKAY') { exit 1 }
Start-Sleep 12
if (-not (Wait-Mode 'uefi' 60)) { 'UEFI did not come up'; exit 1 }
Run "getvar `"arg:A=$AndroidGiB R=2 C=$Country`""
$s = Run "stage `"$Pkg\winpe\oneclick$Piece.img`""; $s
if ($s -notmatch 'OKAY') { exit 1 }
Run 'getvar ramdisk'
"piece $Piece sent"
