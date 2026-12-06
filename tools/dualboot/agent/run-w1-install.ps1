# W1d install (offline driver-store swap): rebuild the small WinPE (PEP from kona-signed\pep-crumb, firmware, elishgpu
# package from work\elish-gpu-kmd\out\package), then run jobs\w1d-install.cmd on the tablet.
# The tablet must be in Android with USB connected.
$r = '<ROOT>'
"pep  " + (Get-FileHash "$r\work\kona-signed\pep-crumb\qcpep8250.sys").Hash
"kmd  " + (Get-FileHash "$r\work\elish-gpu-kmd\out\package-r\elishrgpu.sys").Hash
$b = powershell -NoProfile -ExecutionPolicy Bypass -File "$r\work\winpe-22621\build-pe-small.ps1" -SizeMiB 365 2>&1 | ForEach-Object { "$_" }
$b | Select-Object -Last 8
# 2026-11-20 D1b-0b: the WIM outgrew the 365 MiB image (355.8 + 12.7 MiB media), the image held a cut
# boot.wim and bootmgr stopped with 0xc0000225 winload.efi - twice.  Never store an image whose
# boot.wim is not the whole WIM.
$wimBytes = (Get-Item 'D:\win11arm\work22h2\winpe22621-pe-small.wim').Length
$inImg = ($b | Select-String '"boot_wim_bytes":\s*(\d+)' | ForEach-Object { [int64]$_.Matches[0].Groups[1].Value } | Select-Object -Last 1)
if ($inImg -ne $wimBytes -or -not ($b -match 'ramdisk rc 0')) { "PE IMAGE BAD: wim $wimBytes, in image '$inImg' - not installing"; exit 1 }
"pe image ok: boot.wim $inImg bytes"
Set-Location "$r\work\dualboot\agent"
powershell -NoProfile -ExecutionPolicy Bypass -File .\pe-fast.ps1 -Store -Run jobs\w1d-install.cmd
"install rc $LASTEXITCODE"
