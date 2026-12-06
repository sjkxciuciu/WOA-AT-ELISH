# Build the one-click DIAG ramdisk (winpe\diag.img) from the next1 WIM: same
# drivers/tools as the installer, without the pro.esd piece, startnet runs diag.cmd.
$ErrorActionPreference = 'Continue'
$Root = '<ROOT>'
$Dir = 'D:\win11arm\work22h2'
$Tool = "$Root\work\wimlib\wimlib-imagex.exe"
$Py = "$Root\work\pyfat-venv\Scripts\python.exe"
$Here = "$Root\work\dualboot\oneclick\diag"
$Tmp = "$Dir\winpe22621-frdiag-tmp.wim"
$Wim = "$Dir\winpe22621-frdiag.wim"
$Img = "$Dir\ramdisk-winpe-22621-frdiag.img"
$Check = Join-Path $env:TEMP 'elish-diag-check'
New-Item -ItemType Directory -Force $Check | Out-Null
Copy-Item -LiteralPath "$Dir\winpe22621-next1.wim" -Destination $Tmp -Force -Confirm:$false
$cmds = @('delete --force --recursive \elish\chunks', 'delete --force \elish\chunks.txt',
    "add `"$Here\diag.cmd`" \elish\diag.cmd", "add `"$Here\startnet-diag.cmd`" \Windows\System32\startnet.cmd")
foreach ($c in $cmds) {
    & $Tool update $Tmp 1 "--command=$c" | Out-Null
    if ($LASTEXITCODE -ne 0) { throw "update failed: $c" }
}
if (Test-Path $Wim) { [IO.File]::Delete($Wim) }
& $Tool export $Tmp 1 $Wim --boot | Out-Null
if ($LASTEXITCODE -ne 0) { throw 'export failed' }
[IO.File]::Delete($Tmp)
& $Tool info $Wim --boot 1 | Out-Null
foreach ($p in '\elish\diag.cmd', '\Windows\System32\startnet.cmd') {
    & $Tool extract $Wim 1 $p "--dest-dir=$Check" --no-acls | Out-Null
}
if ((Get-FileHash "$Check\diag.cmd").Hash -ne (Get-FileHash "$Here\diag.cmd").Hash) { throw 'diag.cmd differs' }
if ((Get-FileHash "$Check\startnet.cmd").Hash -ne (Get-FileHash "$Here\startnet-diag.cmd").Hash) { throw 'startnet differs' }
$mb = [math]::Ceiling((Get-Item $Wim).Length / 1MB)
$size = $mb + 48
"wim $mb MiB -> ramdisk $size MiB"
& $Py "$Root\work\winpe-22621\build-ramdisk-gpt.py" "$Dir\media" $Wim $Img $size 'D:\win11arm\work\BCD.v37' 2>$null | Select-String 'sha256|boot_wim_bytes|rc'
if ($LASTEXITCODE -ne 0) { throw 'ramdisk failed' }
"img $((Get-Item $Img).Length) $((Get-FileHash $Img).Hash)"
