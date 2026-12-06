# elish: build gptsplit.exe (console, static CRT) for ARM64 (WinPE) and x64
# (off-device tests on image files), with plain cl/link and the SDK NuGet
# packages in work/wdk-nuget.
$ErrorActionPreference = 'Stop'
$ver = '10.0.26100.6584'
$kit = '10.0.26100.0'
$nuget = (Resolve-Path "$PSScriptRoot\..\..\wdk-nuget").Path
$inc = "$nuget\microsoft.windows.sdk.cpp.$ver\c\Include\$kit"
$vs = 'C:\Program Files (x86)\Microsoft Visual Studio\2022\BuildTools\VC\Tools\MSVC'
$msvc = (Get-ChildItem $vs -Directory | Sort-Object Name | Select-Object -Last 1).FullName

foreach ($tool in 'gptsplit','elisharg','acpiname') {
foreach ($arch in 'arm64', 'x64') {
    $out = "$PSScriptRoot\out\$arch"
    New-Item -ItemType Directory -Force $out | Out-Null
    $sdkLib = "$nuget\microsoft.windows.sdk.cpp.$arch.$ver\c"
    & "$msvc\bin\Hostx64\$arch\cl.exe" /nologo /W4 /WX /O2 /MT /GS /D_CRT_SECURE_NO_WARNINGS `
        "/I$msvc\include" "/I$inc\ucrt" "/I$inc\um" "/I$inc\shared" `
        "/Fo$out\$tool.obj" "$PSScriptRoot\$tool.c" /link /SUBSYSTEM:CONSOLE `
        "/LIBPATH:$msvc\lib\$arch" "/LIBPATH:$sdkLib\ucrt\$arch" "/LIBPATH:$sdkLib\um\$arch" `
        "/OUT:$out\$tool.exe" kernel32.lib
    if ($LASTEXITCODE -ne 0) { throw "build $arch failed" }
    Get-Item "$out\$tool.exe" | Select-Object FullName, Length
}
}

