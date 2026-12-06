# Put the current installer.cmd into the three one-click WIMs, rebuild their
# ramdisks and copy them into the package.  Boot index is set again after each
# update (it gets lost otherwise, see HANDOFF).
# Failures are caught by $LASTEXITCODE: pyfatfs prints a harmless warning on stderr.
$ErrorActionPreference = 'Continue'
$Root = '<ROOT>'
$Dir = 'D:\win11arm\work22h2'
$Pkg = 'D:\win11arm\elish-oneclick\winpe'
$Wim = "$Root\work\wimlib\wimlib-imagex.exe"
$Py = "$Root\work\pyfat-venv\Scripts\python.exe"
$Inst = "$Root\work\dualboot\oneclick\installer.cmd"
$Check = Join-Path $env:TEMP 'elish-installer-check'
New-Item -ItemType Directory -Force $Check | Out-Null
foreach ($n in 1, 2, 3) {
    $wimFile = "$Dir\winpe22621-oneclick$n.wim"
    $img = "$Dir\ramdisk-winpe-22621-oneclick$n.img"
    & $Wim update $wimFile 1 "--command=add `"$Inst`" \elish\installer.cmd"
    if ($LASTEXITCODE -ne 0) { throw "update $n failed" }
    & $Wim info $wimFile --boot 1
    if ($LASTEXITCODE -ne 0) { throw "boot index $n failed" }
    & $Wim extract $wimFile 1 \elish\installer.cmd "--dest-dir=$Check" --no-acls
    if ($LASTEXITCODE -ne 0) { throw "extract $n failed" }
    if ((Get-FileHash "$Check\installer.cmd").Hash -ne (Get-FileHash $Inst).Hash) { throw "installer in WIM $n differs" }
    if (Select-String -Path "$Check\installer.cmd" -Pattern '\.env' -Quiet) { throw "old name in WIM $n" }
    & $Py "$Root\work\winpe-22621\build-ramdisk-gpt.py" "$Dir\media" $wimFile $img 1760 'D:\win11arm\work\BCD.v37'
    if ($LASTEXITCODE -ne 0) { throw "ramdisk $n failed" }
    Copy-Item -LiteralPath $img -Destination "$Pkg\oneclick$n.img" -Force -Confirm:$false
    "oneclick$n $((Get-FileHash "$Pkg\oneclick$n.img").Hash) same=$((Get-FileHash $img).Hash -eq (Get-FileHash "$Pkg\oneclick$n.img").Hash)"
}
