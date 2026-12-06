# Sign the given Kona driver folders, put them into the agent ramdisk as
# \elish\kona\layer\<folder>, then install them and read the result back.
#   kona-layer.ps1 -Tag scm -Dirs 'SOC\System\SCM'
param([string]$Tag, [string[]]$Dirs, [switch]$BuildOnly)
$ErrorActionPreference = 'Continue'
$Root = '<ROOT>'
$Kona = "$Root\work\woa-sources\kona\x\windows_silicon_qcom_kona-main\Drivers"
$Sign = "$Root\work\wdk-nuget\microsoft.windows.sdk.cpp.10.0.26100.6584\c\bin\10.0.26100.0\x64\signtool.exe"
$Pfx = "$Root\work\touch-driver\cert\elish-test.pfx"
$Tool = "$Root\work\wimlib\wimlib-imagex.exe"
$Base = 'D:\win11arm\work22h2\winpe22621-agent-kona.wim'
$Wim = "D:\win11arm\work22h2\winpe22621-layer-$Tag.wim"
$Img = "D:\win11arm\work22h2\ramdisk-winpe-22621-layer-$Tag.img"
$Out = "$Root\work\kona-signed\$Tag"
$Uefi = "$Root\outputs\uefi-usb-binding\gpuv9\boot-elish-gpuv9-8g.img"
$Log = "$Root\outputs\windows-port"
New-Item -ItemType Directory -Force $Out | Out-Null
foreach ($d in $Dirs) {
    $name = Split-Path $d -Leaf
    Copy-Item "$Kona\$d" "$Out\$name" -Recurse -Force -Confirm:$false
    $files = Get-ChildItem "$Out\$name" -File | Where-Object { $_.Extension -in '.sys', '.cat' -or $_.Extension -eq '.dll' }
    foreach ($f in $files) {
        & $Sign sign /fd SHA256 /f $Pfx /p elish $f.FullName | Select-Object -Last 1
        if ($LASTEXITCODE -ne 0) { throw "sign $($f.Name) failed" }
    }
}
Copy-Item -LiteralPath $Base -Destination $Wim -Force -Confirm:$false
& $Tool update $Wim 1 "--command=add `"$Out`" \elish\kona\layer" 2>$null | Out-Null
if ($LASTEXITCODE -ne 0) { throw 'update failed' }
& $Tool info $Wim --boot 1 | Out-Null
& "$Root\work\pyfat-venv\Scripts\python.exe" "$Root\work\winpe-22621\build-ramdisk-gpt.py" 'D:\win11arm\work22h2\media' $Wim $Img 640 'D:\win11arm\work\BCD.v37' 2>$null | Select-String '"sha256"'
if ($LASTEXITCODE -ne 0) { throw 'ramdisk failed' }
if ($BuildOnly) { 'built'; exit 0 }
Set-Location "$Root\work\dualboot\agent"
powershell -NoProfile -ExecutionPolicy Bypass -File .\elish-agent.ps1 -Run jobs\kona-layer.cmd -Img $Img -Windows -WinUefi $Uefi -Out "$Log\layer-$Tag-install.txt"
Start-Sleep 5
powershell -NoProfile -ExecutionPolicy Bypass -File .\elish-agent.ps1 -Run jobs\kona-read.cmd -Img $Img -Uefi "$Root\outputs\uefi-usb-binding\gpuv3\boot-elish-gpuv3-8g.img" -Pick crash.dmp -Out "$Log\layer-$Tag-read.txt"
