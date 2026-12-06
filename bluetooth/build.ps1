# elish: build elishbt.sys (QCA6390 Bluetooth UART transport, KMDF 1.15,
# ARM64) with plain cl/link and the WDK/SDK NuGet packages, like
# work\touch-driver\build.ps1.
param(
    [string]$Source = "$PSScriptRoot\elishbt",
    [string]$Out = "$PSScriptRoot\out\elishbt"
)
$ErrorActionPreference = 'Stop'

$ver = '10.0.26100.6584'
$kit = '10.0.26100.0'
$nuget = (Resolve-Path "$PSScriptRoot\..\wdk-nuget").Path
$wdk = "$nuget\microsoft.windows.wdk.arm64.$ver\c"
$sdk = "$nuget\microsoft.windows.sdk.cpp.$ver\c"
$kmdf = '1.15'

$vs = 'C:\Program Files (x86)\Microsoft Visual Studio\2022\BuildTools\VC\Tools\MSVC'
$msvc = (Get-ChildItem $vs -Directory | Sort-Object Name | Select-Object -Last 1).FullName
$bin = "$msvc\bin\Hostx64\arm64"
$cl = "$bin\cl.exe"
$link = "$bin\link.exe"
New-Item -ItemType Directory -Force "$Out\obj" | Out-Null

$inc = @("$wdk\Include\$kit\km", "$wdk\Include\$kit\km\crt", "$wdk\Include\$kit\shared",
    "$sdk\Include\$kit\shared", "$wdk\Include\wdf\kmdf\$kmdf")
$defs = @('_ARM64_', 'ARM64', '_WIN64', 'STD_CALL', 'CONDITION_HANDLING=1', 'NT_INST=0',
    'WIN32=100', '_NT1X_=100', 'WINNT=1', '_WIN32_WINNT=0x0A00', 'WINVER=0x0A00',
    'NTDDI_VERSION=0x0A00000C', 'POOL_NX_OPTIN=1', '_USE_DECLSPECS_FOR_SAL=1',
    'KMDF_VERSION_MAJOR=1', "KMDF_VERSION_MINOR=$($kmdf.Split('.')[1])")
# /GS-: see work\touch-driver\build.ps1 (BufferOverflowFastFailK.lib mismatch).
$clArgs = @('/nologo', '/c', '/kernel', '/Zi', '/W4', '/WX', '/O2', '/Oy-', '/GS-', '/Gy', '/GF',
    '/Zp8', '/Zc:wchar_t-', '/Zc:forScope', '/Zc:inline', '/Qspectre', '/wd4201', '/wd4214', '/wd4324',
    "/Fd$Out\elishbt.pdb") + ($defs | ForEach-Object { "/D$_" }) + ($inc | ForEach-Object { "/I$_" })

& $cl @clArgs "/Fo$Out\obj\elishbt.obj" "$Source\elishbt.c"
if ($LASTEXITCODE -ne 0) { throw 'cl failed' }

$lib = "$wdk\Lib\$kit\km\arm64"
$wdf = "$wdk\Lib\wdf\kmdf\arm64\$kmdf"
& $link /nologo /DRIVER /SUBSYSTEM:NATIVE,10.00 /ENTRY:FxDriverEntry /MACHINE:ARM64 `
    /NODEFAULTLIB /INCREMENTAL:NO /RELEASE /OPT:REF /OPT:ICF /DEBUG `
    /MERGE:_TEXT=.text /MERGE:_PAGE=PAGE /SECTION:INIT,d `
    "/LIBPATH:$lib" "/LIBPATH:$wdf" "/OUT:$Out\elishbt.sys" "/PDB:$Out\elishbt.pdb" `
    BufferOverflowFastFailK.lib ntoskrnl.lib hal.lib WdfLdr.lib WdfDriverEntry.lib "$Out\obj\elishbt.obj"
if ($LASTEXITCODE -ne 0) { throw 'link failed' }

$infText = [IO.File]::ReadAllText("$Source\elishbt.inf").Replace('$ARCH$', 'arm64')
[IO.File]::WriteAllText("$Out\elishbt.inf", $infText, [Text.Encoding]::ASCII)
$infverif = "$nuget\microsoft.windows.wdk.x64.$ver\c\tools\$kit\x64\infverif.exe"
& $infverif /w "$Out\elishbt.inf"
if ($LASTEXITCODE -ne 0) { throw 'InfVerif rejected elishbt.inf' }
Get-Item "$Out\elishbt.sys" | Select-Object Name, Length, LastWriteTime
