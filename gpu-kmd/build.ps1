# elish: build the render-only WDDM 2.0 KMD (elishrgpu.sys) for ARM64, stamp the INF, make
# and sign the catalog with the elish test certificate.
#
#   powershell -File work\elish-gpu-kmd\build.ps1
param([string]$Out = "$PSScriptRoot\out")
$ErrorActionPreference = 'Stop'

$ver = '10.0.26100.6584'
$kit = '10.0.26100.0'
$nuget = (Resolve-Path "$PSScriptRoot\..\wdk-nuget").Path
$wdk = "$nuget\microsoft.windows.wdk.arm64.$ver\c"
$sdk = "$nuget\microsoft.windows.sdk.cpp.$ver\c"
$vs = 'C:\Program Files (x86)\Microsoft Visual Studio\2022\BuildTools\VC\Tools\MSVC'
$msvc = (Get-ChildItem $vs -Directory | Sort-Object Name | Select-Object -Last 1).FullName
$bin = "$msvc\bin\Hostx64\arm64"
$pkg = "$Out\package-r"

New-Item -ItemType Directory -Force "$Out\obj", $pkg | Out-Null

$inc = @("$wdk\Include\$kit\km", "$wdk\Include\$kit\km\crt", "$wdk\Include\$kit\shared",
    "$sdk\Include\$kit\shared")
$defs = @('_ARM64_', 'ARM64', '_WIN64', 'STD_CALL', 'CONDITION_HANDLING=1', 'NT_INST=0',
    'WIN32=100', '_NT1X_=100', 'WINNT=1', '_WIN32_WINNT=0x0A00', 'WINVER=0x0A00',
    'NTDDI_VERSION=0x0A000008', 'POOL_NX_OPTIN=1', '_USE_DECLSPECS_FOR_SAL=1',
    # Structure layouts as dxgkrnl expects them for the version we register.
    'DXGKDDI_INTERFACE_VERSION=0x5023')
$clArgs = @('/nologo', '/c', '/kernel', '/Zi', '/W4', '/WX', '/O2', '/Oy-', '/GS-', '/Gy', '/GF',
    '/Zp8', '/Zc:wchar_t-', '/Zc:forScope', '/Zc:inline', '/fp:precise', '/Qspectre',
    '/wd4146', '/wd4214', '/wd4201', '/wd4324', '/FS', "/Fd$Out\elishgpu.pdb") +
    ($defs | ForEach-Object { "/D$_" }) + ($inc | ForEach-Object { "/I$_" })

$obj = "$Out\obj\elishgpu.obj"
& "$bin\cl.exe" @clArgs "/Fo$obj" "$PSScriptRoot\src\elishgpu.c"
if ($LASTEXITCODE -ne 0) { throw 'cl failed' }

$lib = "$wdk\Lib\$kit\km\arm64"
& "$bin\link.exe" /nologo /DRIVER /SUBSYSTEM:NATIVE,10.00 /ENTRY:DriverEntry /MACHINE:ARM64 `
    /NODEFAULTLIB /INCREMENTAL:NO /RELEASE /OPT:REF /OPT:ICF /DEBUG `
    /MERGE:_TEXT=.text /MERGE:_PAGE=PAGE /SECTION:INIT,d `
    /IGNORE:4198,4010,4037,4039,4065,4070,4078,4087,4089,4221,4108,4088,4218,4235 `
    "/LIBPATH:$lib" "/OUT:$pkg\elishrgpu.sys" "/PDB:$Out\elishgpu.pdb" `
    BufferOverflowFastFailK.lib ntoskrnl.lib hal.lib displib.lib ntstrsafe.lib libcntpr.lib $obj
if ($LASTEXITCODE -ne 0) { throw 'link failed' }

$pfx = "$PSScriptRoot\..\touch-driver\cert\elish-test.pfx"
$sign = "$sdk\bin\$kit\x64\signtool.exe"
& $sign sign /fd SHA256 /f $pfx /p elish "$pkg\elishrgpu.sys"
if ($LASTEXITCODE -ne 0) { throw 'sign sys failed' }

# INF: stamp $ARCH$ (StampInf's job) and the driver version.
$infText = [IO.File]::ReadAllText("$PSScriptRoot\src\elishrgpu.inf").Replace('$ARCH$', 'arm64')
[IO.File]::WriteAllText("$pkg\elishrgpu.inf", $infText, [Text.Encoding]::ASCII)
$infverif = "$nuget\microsoft.windows.wdk.x64.$ver\c\tools\$kit\x64\infverif.exe"
& $infverif /w "$pkg\elishrgpu.inf"
if ($LASTEXITCODE -ne 0) { throw 'InfVerif rejected elishrgpu.inf' }

$inf2cat = "$nuget\microsoft.windows.wdk.x64.$ver\c\bin\$kit\x86\Inf2Cat.exe"
if (Test-Path "$pkg\elishrgpu.cat") { Remove-Item "$pkg\elishrgpu.cat" }
& $inf2cat /driver:$pkg /os:10_GE_ARM64 /uselocaltime
if ($LASTEXITCODE -ne 0) { throw 'Inf2Cat failed' }
& $sign sign /fd SHA256 /f $pfx /p elish "$pkg\elishrgpu.cat"
if ($LASTEXITCODE -ne 0) { throw 'sign cat failed' }
Copy-Item "$PSScriptRoot\..\touch-driver\cert\elish-test.cer" $pkg -Force

Get-ChildItem $pkg | ForEach-Object { '{0,-16} {1,8} {2}' -f $_.Name, $_.Length, (Get-FileHash $_.FullName).Hash.Substring(0, 16) }
