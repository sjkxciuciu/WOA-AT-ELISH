# Build the next one-click package in D:\win11arm\elish-oneclick-next: current
# package + brightness (elishbl release, v174 UEFI) + clock fix.  The current
# package stays as it is until this one is proven on a tablet.
$ErrorActionPreference = 'Continue'
$Root = '<ROOT>'
$Dir = 'D:\win11arm\work22h2'
$Old = 'D:\win11arm\elish-oneclick'
$New = 'D:\win11arm\elish-oneclick-next'
$Tool = "$Root\work\wimlib\wimlib-imagex.exe"
$Rel = "$Root\outputs\brightness-release"
$Drv = "$Root\work\dualboot\oneclick\drivers.cmd"
$Check = Join-Path $env:TEMP 'elish-next-check'
New-Item -ItemType Directory -Force $Check, "$New\winpe", "$New\uefi" | Out-Null
Get-ChildItem $Old -Exclude winpe, uefi | Copy-Item -Destination $New -Recurse -Force -Confirm:$false
Copy-Item "$Root\outputs\uefi-usb-binding\v174\*.img" "$New\uefi" -Force -Confirm:$false
foreach ($f in 'elish-oneclick.ps1', 'boot-windows.ps1', 'platform-check.txt') {
    if (Test-Path "$New\$f") {
        $t = [IO.File]::ReadAllText("$New\$f", [Text.Encoding]::UTF8).Replace('v170', 'v174')
        [IO.File]::WriteAllText("$New\$f", $t, (New-Object Text.UTF8Encoding $true))
    }
}
foreach ($n in 1, 2, 3) {
    $Src = "$Dir\winpe22621-oneclick$n.wim"
    $Wim = "$Dir\winpe22621-next$n.wim"
    Copy-Item -LiteralPath $Src -Destination $Wim -Force -Confirm:$false
    $adds = @(@($Drv, '\elish\drivers.cmd'), @("$Rel\elishbl.sys", '\elish\bl\elishbl.sys'),
        @("$Rel\elishbl.inf", '\elish\bl\elishbl.inf'), @("$Rel\brightness.exe", '\elish\bl\brightness.exe'))
    foreach ($a in $adds) {
        & $Tool update $Wim 1 "--command=add `"$($a[0])`" $($a[1])" 2>$null | Out-Null
        if ($LASTEXITCODE -ne 0) { throw "update $($a[1]) in $n failed" }
    }
    & $Tool info $Wim --boot 1 | Out-Null
    & $Tool extract $Wim 1 \elish\drivers.cmd "--dest-dir=$Check" --no-acls | Out-Null
    if ((Get-FileHash "$Check\drivers.cmd").Hash -ne (Get-FileHash $Drv).Hash) { throw "drivers.cmd differs in $n" }
    & "$Root\work\pyfat-venv\Scripts\python.exe" "$Root\work\winpe-22621\build-ramdisk-gpt.py" "$Dir\media" $Wim "$New\winpe\oneclick$n.img" 1760 'D:\win11arm\work\BCD.v37' 2>$null | Select-String '"sha256"'
    if ($LASTEXITCODE -ne 0) { throw "ramdisk $n failed" }
}
Get-ChildItem "$New\winpe\*.json", "$New\winpe\*.part" -ErrorAction SilentlyContinue | ForEach-Object { [IO.File]::Delete($_.FullName) }
Get-ChildItem $New -Recurse -File | Select-Object @{n='P';e={$_.FullName.Substring($New.Length)}}, Length | Format-Table -AutoSize | Out-String -Width 100
'build-next done'
