# elish: build the minimal SM8250 PEP for ARM64 with plain cl/link, as
# work\touch-driver\build.ps1 does.  Output name matches the qcpep service binary.
#
#   powershell -File work\sm8250-pep\build.ps1
param([string]$Out = "$PSScriptRoot\out")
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

New-Item -ItemType Directory -Force "$Out\obj" | Out-Null

$inc = @("$wdk\Include\$kit\km", "$wdk\Include\$kit\km\crt", "$wdk\Include\$kit\shared",
    "$sdk\Include\$kit\shared", "$wdk\Include\wdf\kmdf\$kmdf")
$defs = @('_ARM64_', 'ARM64', '_WIN64', 'STD_CALL', 'CONDITION_HANDLING=1',
    'NT_INST=0', 'WIN32=100', '_NT1X_=100', 'WINNT=1', '_WIN32_WINNT=0x0A00',
    'WINVER=0x0A00', 'NTDDI_VERSION=0x0A000000', 'POOL_NX_OPTIN=1',
    '_USE_DECLSPECS_FOR_SAL=1',
    'KMDF_VERSION_MAJOR=1', "KMDF_VERSION_MINOR=$($kmdf.Split('.')[1])", 'DRIVER')
# /GS-: see work\touch-driver\build.ps1.
$clArgs = @('/nologo', '/c', '/kernel', '/Zi', '/W4', '/WX', '/O2', '/Oy-', '/GS-', '/Gy',
    '/GF', '/Zp8', '/Zc:wchar_t-', '/Zc:forScope', '/Zc:inline', '/fp:precise',
    '/Qspectre', '/wd4146', '/wd4214', '/wd4324', '/wd4068', '/wd4996', '/FS', "/Fd$Out\qcpep8250.pdb") +
    ($defs | ForEach-Object { "/D$_" }) + ($inc | ForEach-Object { "/I$_" })

$sources = @('pep.c', 'gmu_fw.c', 'gmu_boot.c', 'gmu_hfi.c', 'gpu_smmu.c', 'gmu_run.c', 'gpu_cp.c')
$o = @()
foreach ($src in $sources) {
    $obj = "$Out\obj\" + [IO.Path]::GetFileNameWithoutExtension($src) + '.obj'
    & "$bin\cl.exe" @clArgs "/Fo$obj" "$PSScriptRoot\src\$src"
    if ($LASTEXITCODE -ne 0) { throw "cl failed on $src" }
    $o += $obj
}

$smcObj = "$Out\obj\smc.obj"
& "$bin\armasm64.exe" -nologo "$PSScriptRoot\src\smc.asm" -o $smcObj
if ($LASTEXITCODE -ne 0) { throw 'armasm64 failed on smc.asm' }
$o += $smcObj

$lib = "$wdk\Lib\$kit\km\arm64"
$wdf = "$wdk\Lib\wdf\kmdf\arm64\$kmdf"
& "$bin\link.exe" /nologo /DRIVER /SUBSYSTEM:NATIVE,10.00 /ENTRY:FxDriverEntry /MACHINE:ARM64 `
    /NODEFAULTLIB /INCREMENTAL:NO /RELEASE /OPT:REF /OPT:ICF /DEBUG `
    /MERGE:_TEXT=.text /MERGE:_PAGE=PAGE /SECTION:INIT,d `
    /IGNORE:4198,4010,4037,4039,4065,4070,4078,4087,4089,4221,4108,4088,4218,4235 `
    "/LIBPATH:$lib" "/LIBPATH:$wdf" "/OUT:$Out\qcpep8250.sys" "/PDB:$Out\qcpep8250.pdb" `
    BufferOverflowFastFailK.lib ntoskrnl.lib hal.lib WdfLdr.lib WdfDriverEntry.lib $o
if ($LASTEXITCODE -ne 0) { throw 'link failed' }

$sign = "$nuget\microsoft.windows.sdk.cpp.$ver\c\bin\$kit\x64\signtool.exe"
& $sign sign /fd SHA256 /f "$PSScriptRoot\..\touch-driver\cert\elish-test.pfx" /p elish "$Out\qcpep8250.sys"
if ($LASTEXITCODE -ne 0) { throw 'sign failed' }
Get-FileHash "$Out\qcpep8250.sys" -Algorithm SHA256 | Select-Object Hash
(Get-Item "$Out\qcpep8250.sys").Length
