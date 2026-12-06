# Small agent WinPE that fits on the 512 MiB esp as \elish\pe.img: no CJK fonts,
# speech or driver payloads.  Output: ramdisk-winpe-22621-pe-small.img.
param([int]$SizeMiB = 430)
$ErrorActionPreference = 'Continue'
$Root = '<ROOT>'
$Tool = "$Root\work\wimlib\wimlib-imagex.exe"
$Src = 'D:\win11arm\work22h2\winpe22621-agent-kona.wim'
$Wim = 'D:\win11arm\work22h2\winpe22621-pe-small.wim'
$Media = 'D:\win11arm\work22h2\media-small'
$Img = 'D:\win11arm\work22h2\ramdisk-winpe-22621-pe-small.img'
$Sp = $env:TEMP
Copy-Item -LiteralPath $Src -Destination $Wim -Force -Confirm:$false
& $Tool dir $Wim 1 2>$null | Out-File "$Sp\pe-dir.txt" -Encoding utf8
$del = Get-Content "$Sp\pe-dir.txt" | Where-Object {
    $_ -match '^\\Windows\\Speech' -or $_ -match '(?i)^\\Windows\\Fonts\\(mingliu|msjh|msyh|malgun|meiryo|yugoth|msgothic|simsun|gulim|batang|mingub)' -or
    $_ -match '(?i)^\\Windows\\WinSxS\\[^\\]*(font-truetype-(mingliu|msjh|microsoftyahei|simsun|malgun|meiryo|yugothic|msgothic)|speech)' -or
    $_ -match '^\\elish\\(fw|bt|kona)($|\\)'
}
$top = $del | Where-Object { $_ -match '^\\Windows\\Speech$|^\\Windows\\WinSxS\\[^\\]+$|^\\Windows\\Fonts\\[^\\]+$|^\\elish\\(fw|bt|kona)$' }
# Servicing data and side-by-side payloads WinPE tools here do not load: keep
# only the common-controls, GDI+ and VC runtime assemblies and the manifests.
$top += Get-Content "$Sp\pe-dir.txt" | Where-Object {
    $_ -match '(?i)^\\Windows\\servicing$' -or   # keep \Windows\Boot: the loader needs bootres.dll
    ($_ -match '^\\Windows\\WinSxS\\[^\\]+$' -and $_ -notmatch '(?i)common-controls|gdiplus|\.vc\d|manifests|filemaps|pending|catalogs')
}
$top = $top | Select-Object -Unique
"delete entries: $($top.Count)"
$cmd = $top | ForEach-Object { "delete --force --recursive `"$($_ -replace '\\','/')`"" }
[IO.File]::WriteAllLines("$Sp\pe-del.txt", $cmd)
Get-Content "$Sp\pe-del.txt" | & $Tool update $Wim 1 2>$null | Out-Null
"update rc $LASTEXITCODE"
& $Tool update $Wim 1 "--command=add `"$Root\work\kona-signed\pep-crumb\qcpep8250.sys`" \elish\pepc\qcpep8250.sys" 2>$null | Out-Null
& $Tool update $Wim 1 "--command=add `"$Root\outputs\gpu-firmware\a650_gmu.bin`" \elish\pepc\a650_gmu.bin" 2>$null | Out-Null
& $Tool update $Wim 1 "--command=add `"$Root\outputs\gpu-firmware\a650_sqe.fw`" \elish\pepc\a650_sqe.fw" 2>$null | Out-Null
& $Tool update $Wim 1 "--command=add `"$Root\outputs\gpu-firmware\vendor-zap\a650_zap.elf`" \elish\pepc\a650_zap.elf" 2>$null | Out-Null
& $Tool update $Wim 1 "--command=add `"$Root\work\elish-gpu-kmd\out\package-r`" \elish\gpukmd" 2>$null | Out-Null
& $Tool update $Wim 1 "--command=add `"$Root\work\wdk-nuget\microsoft.windows.wdk.arm64.10.0.26100.6584\c\tools\10.0.26100.0\ARM64\devcon.exe`" \elish\tools\devcon.exe" 2>$null | Out-Null
# 2026-11-15: headgrab prints a file's first bytes as hex (crash-dump header in pagefile.sys).
& $Tool update $Wim 1 "--command=add `"$Root\work\dualboot\agent\tools\headgrab.exe`" \elish\tools\headgrab.exe" 2>$null | Out-Null
# 2026-11-16 W2b: eltest = D3DKMT test client for the elish GPU driver (run by the one-shot).
& $Tool update $Wim 1 "--command=add `"$Root\work\dualboot\agent\tools\eltest.exe`" \elish\tools\eltest.exe" 2>$null | Out-Null
# 2026-11-16 W3a: turnip (vulkan_freedreno.dll + libz-1.dll, llvm-mingw build of Mesa 26.2.7 with the
# wddm backend) and its test client vktest.exe (work\mesa-build\out\vk).
& $Tool update $Wim 1 "--command=add `"$Root\work\mesa-build\out\vk`" \elish\tools\vk" 2>$null | Out-Null
# 2026-11-17 W4a: DXVK 3.1.1 (d3d11.dll + dxgi.dll, llvm-mingw ARM64 build, work\dxvk) and d3d11test.exe.
# S1 (2026-11-29): ARM64 DXVK test payload left out (already in C:\elish\dxvk, tests off; image room for the x64 kit + x64 UMD).
# & $Tool update $Wim 1 "--command=add `"$Root\work\dxvk\out`" \elish\tools\dxvk" 2>$null | Out-Null
# 2026-11-17 W5a: vkd3d-proton 3.1 (d3d12.dll + d3d12core.dll, ARM64) + DXVK dxgi.dll + d3d12test.exe.
# S1: ARM64 vkd3d test payload left out (already in C:\elish\d3d12).
# & $Tool update $Wim 1 "--command=add `"$Root\work\vkd3d\out`" \elish\tools\d3d12" 2>$null | Out-Null
# 2026-11-17 D2a: elishumd.dll (elishrgpu's D3D user-mode driver: Mesa d3d10umd + zink) + sysd3d11test + crashwrap.
& $Tool update $Wim 1 "--command=add `"$Root\work\mesa-build\out\umd`" \elish\tools\umd" 2>$null | Out-Null
# 2026-11-29 G1: x64 kit (x64 turnip + loader, x64 DXVK d3d8-11, x64 vkd3d-proton, tests, Startup launcher).
# 2026-11-29 Wi-Fi W1: read-only Wi-Fi diagnostics launcher (work\dualboot\wifi\w1).
if (Test-Path "$Root\work\dualboot\wifi\w1\elish-wifi-w1.cmd") { & $Tool update $Wim 1 "--command=add `"$Root\work\dualboot\wifi\w1`" \elish\tools\wifi" 2>$null | Out-Null }
if (Test-Path "$Root\work\mesa-build\out\g1-x64\vk64\vulkan_freedreno.dll") { & $Tool update $Wim 1 "--command=add `"$Root\work\mesa-build\out\g1-x64`" \elish\tools\g1" 2>$null | Out-Null }
"crumb rc $LASTEXITCODE"
& $Tool update $Wim 1 "--command=add `"$Root\work\kona-signed\smmu`" \elish\smmu" 2>$null | Out-Null
& $Tool update $Wim 1 "--command=add `"$Root\work\kona-signed\smmu-crumb`" \elish\smmuc" 2>$null | Out-Null
"smmu rc $LASTEXITCODE"
# 2026-12-01 speed: first a fast optimize (data already LZX-compressed in the source WIM is copied as is,
# only the files added above get LZX:100); the full --recompress (slow, CPU-heavy) runs only when the
# result would not fit the image.  run-w1-install.ps1 still refuses an image whose boot.wim is cut.
& $Tool optimize $Wim --compress=LZX:100 2>$null | Select-Object -Last 1
$fastBytes = (Get-Item $Wim).Length
"fast optimize: wim $fastBytes bytes"
if ($fastBytes -gt 366000000) {
    'too big for the image: full recompress'
    & $Tool optimize $Wim --compress=LZX:100 --recompress 2>$null | Select-Object -Last 1
}
& $Tool info $Wim --boot 1 | Out-Null
'wim MiB ' + [int]((Get-Item $Wim).Length / 1MB)
if (Test-Path $Media) { Remove-Item $Media -Recurse -Force -Confirm:$false }
Copy-Item 'D:\win11arm\work22h2\media' $Media -Recurse -Force -Confirm:$false
Get-ChildItem "$Media\efi\microsoft\boot\fonts" -File | Where-Object { $_.Name -notmatch '(?i)^(segmono|segoe|wgl4)' } | Remove-Item -Force -Confirm:$false
if (Test-Path "$Media\boot\fonts") { Get-ChildItem "$Media\boot\fonts" -File | Where-Object { $_.Name -notmatch '(?i)^(segmono|segoe|wgl4)' } | Remove-Item -Force -Confirm:$false }
& "$Root\work\pyfat-venv\Scripts\python.exe" "$Root\work\winpe-22621\build-ramdisk-gpt.py" $Media $Wim $Img $SizeMiB 'D:\win11arm\work\BCD.v37' 2>$null | Select-String '"sha256"|"boot_wim_bytes"'
"ramdisk rc $LASTEXITCODE"
'img MiB ' + [int]((Get-Item $Img).Length / 1MB)
