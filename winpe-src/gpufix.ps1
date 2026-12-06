# elish GPU package, one-shot on the boot after the WinPE step (service elishgpufix, SYSTEM).
# state.txt (written by gpu-install.cmd): install = KMD still to install, done = only report.
# Steps for "install":
#  1. the PEP must be bound to ACPI\QCOM2519 (service qcpep) and have written elish-pep.log
#     this boot - else the Adreno has no power and the KMD must not start.  If the device has
#     another instance id than the one written offline, its key gets our binding and the
#     one-shot runs again on the next boot (power off + on).
#  2. test certificate, devcon install elishrgpu.inf ROOT\ELISHGPU, UMD names (D3D9/10/11),
#     UMD DLLs into the driver store folder, then the final display mode (mode.txt).
$ErrorActionPreference = 'Continue'
$log = 'C:\elish\gpu-firstboot.log'
function L($t) { "$(Get-Date -Format 'yyyy-MM-dd HH:mm:ss') $t" | Out-File $log -Append -Encoding utf8 }
function Note($t) {
    [IO.File]::WriteAllText('C:\Users\Public\Desktop\GPU安装结果.txt', $t + "`r`n", (New-Object Text.UTF8Encoding $true))
}
function Arm-Again {
    $k = 'HKLM:\SYSTEM\CurrentControlSet\Services\elishgpufix'
    New-Item $k -Force | Out-Null
    Set-ItemProperty $k Type 16 -Type DWord
    Set-ItemProperty $k Start 2 -Type DWord
    Set-ItemProperty $k ErrorControl 0 -Type DWord
    Set-ItemProperty $k ImagePath '%SystemRoot%\System32\cmd.exe /c start /min C:\elish\gpu\gpufix-run.cmd' -Type ExpandString
    Set-ItemProperty $k ObjectName 'LocalSystem'
}
if (Test-Path $log) { Copy-Item $log 'C:\elish\gpu-firstboot-prev.log' -Force; Remove-Item $log -Force }
sc.exe delete elishgpufix | Out-Null
L 'gpufix start, waiting 90 s (PEP passes)'
Start-Sleep 90
$state = "$(Get-Content C:\elish\gpu\state.txt -ErrorAction SilentlyContinue | Select-Object -First 1)".Trim()
$mode = "$(Get-Content C:\elish\gpu\mode.txt -ErrorAction SilentlyContinue | Select-Object -First 1)".Trim()
L "state [$state] mode [$mode]"
if ((Get-Date) -lt [datetime]'2026-12-06') { Set-Date -Date '2026-12-06 12:00' | Out-Null; L 'clock moved to 2026-12-06' }
$boot = (Get-CimInstance Win32_OperatingSystem).LastBootUpTime
L "boot time $boot"

# ---- 1. PEP ----
$peps = @(Get-PnpDevice -PresentOnly -ErrorAction SilentlyContinue | Where-Object { $_.InstanceId -like 'ACPI\QCOM2519\*' })
$pepBound = $false
foreach ($d in $peps) {
    $svc = (Get-PnpDeviceProperty -InstanceId $d.InstanceId -KeyName DEVPKEY_Device_Service -ErrorAction SilentlyContinue).Data
    L "PEP device $($d.InstanceId) status $($d.Status) service [$svc] problem $($d.Problem)"
    if ($svc -eq 'qcpep' -and $d.Status -eq 'OK') { $pepBound = $true }
}
if ($peps.Count -eq 0) { L 'PEP device ACPI\QCOM2519 not present: the UEFI has no PEP0 (use the fgpu UEFI)' }
$pl = Get-Item C:\Windows\elish-pep.log -ErrorAction SilentlyContinue
$pepRan = $pl -and $pl.LastWriteTime -gt $boot
L "elish-pep.log written this boot: $pepRan ($($pl.LastWriteTime))"
if ($pl) { Get-Content $pl.FullName -Tail 15 | ForEach-Object { L "  pep| $_" } }

if ($state -eq 'install' -and -not ($pepBound -and $pepRan)) {
    $src = 'HKLM:\SYSTEM\CurrentControlSet\Enum\ACPI\QCOM2519\2&daba3ff&0'
    $fixed = 0
    if (Test-Path $src) {
        $v = Get-ItemProperty $src
        foreach ($d in $peps) {
            $k = "HKLM:\SYSTEM\CurrentControlSet\Enum\$($d.InstanceId)"
            if ($k -eq $src) { continue }
            foreach ($n in 'Service', 'Class', 'ClassGUID', 'Driver', 'Mfg', 'DeviceDesc') { Set-ItemProperty $k $n $v.$n }
            Set-ItemProperty $k ConfigFlags 0 -Type DWord
            L "PEP binding written to $k (driver key $($v.Driver))"
            $fixed++
        }
    }
    Arm-Again
    L "PEP not running yet (bound $pepBound, ran $pepRan, keys fixed $fixed): GPU driver NOT installed, one-shot armed for the next boot"
    Note "GPU 驱动还没装完：电源驱动（PEP）这次没有运行。`r`n请长按电源键 10-15 秒关机（不要点重启），再运行 进入Windows.cmd 开机一次，等 5 分钟。`r`n还是这样的话，运行 刷入GPU.cmd 选 4 取日志发给作者。"
    exit 0
}

# ---- 2. KMD ----
if ($state -eq 'install') {
    certutil -addstore -f Root C:\elish\gpu\kmd\elish-test.cer 2>&1 | ForEach-Object { L "  cert| $_" }
    certutil -addstore -f TrustedPublisher C:\elish\gpu\kmd\elish-test.cer 2>&1 | ForEach-Object { L "  cert| $_" }
    $have = @(Get-PnpDevice -ErrorAction SilentlyContinue | Where-Object { $_.HardwareID -contains 'ROOT\ELISHGPU' })
    if ($have.Count -eq 0) {
        & C:\elish\gpu\devcon.exe install C:\elish\gpu\kmd\elishrgpu.inf ROOT\ELISHGPU 2>&1 | ForEach-Object { L "  devcon| $_" }
        Start-Sleep 20
    } else { L "ROOT\ELISHGPU already exists: $($have.InstanceId -join ', ')" }
    $dev = Get-PnpDevice -ErrorAction SilentlyContinue | Where-Object { $_.HardwareID -contains 'ROOT\ELISHGPU' } | Select-Object -First 1
    if (-not $dev) { L 'ROOT\ELISHGPU device missing after devcon: stop'; Note 'GPU 驱动安装失败（devcon）。运行 刷入GPU.cmd 选 4 取日志发给作者。'; exit 1 }
    $drv = (Get-PnpDeviceProperty -InstanceId $dev.InstanceId -KeyName DEVPKEY_Device_Driver).Data
    L "device $($dev.InstanceId) driver key $drv status $($dev.Status)"
    $ck = "HKLM:\SYSTEM\CurrentControlSet\Control\Class\$drv"
    Set-ItemProperty $ck UserModeDriverName -Type MultiString -Value @('elishumd.dll', 'elishumd.dll', 'elishumd.dll')
    Set-ItemProperty $ck UserModeDriverNameWow -Type MultiString -Value @('elishumd.dll', 'elishumd.dll', 'elishumd.dll')
    Set-ItemProperty $ck SoftGPUAdapter 1 -Type DWord
    $dp = "HKLM:\SYSTEM\CurrentControlSet\Enum\$($dev.InstanceId)\Device Parameters"
    New-Item $dp -Force | Out-Null
    Set-ItemProperty $dp SoftGPUAdapter 1 -Type DWord
    foreach ($f in Get-ChildItem 'C:\Windows\System32\DriverStore\FileRepository' -Directory -Filter 'elishrgpu.inf_arm64_*') {
        Copy-Item C:\elish\umd\elishumd.dll, C:\elish\umd\elishumd_arm64.dll, C:\elish\umd\elishumd_x64.dll $f.FullName -Force
        L "UMD copied to $($f.FullName)"
    }
    $p = 'HKLM:\SYSTEM\CurrentControlSet\Services\elishrgpu\Parameters'
    New-Item $p -Force | Out-Null
    Set-ItemProperty $p UmdAllow 'dwm.exe;dxgiadaptercache.exe;SystemSettings.exe;Taskmgr.exe'
    $gpu0 = 'HKLM:\SYSTEM\CurrentControlSet\Enum\ACPI\VEN_QCOM&DEV_253A&SUBSYS_MTP08250&REV_0510\0'
    if ($mode -eq 'gpu') {
        Set-ItemProperty $p DisplayEnable 1 -Type DWord
        if (Test-Path $gpu0) { Set-ItemProperty $gpu0 ConfigFlags 1 -Type DWord; L 'GPU0 (Basic Display) disabled for the next boot' }
        else { L 'GPU0 key not found - Basic Display stays (screen stays on Basic Display)' }
        Copy-Item C:\elish\umd\elish-display.cmd 'C:\ProgramData\Microsoft\Windows\Start Menu\Programs\StartUp\elish-display.cmd' -Force
    } else {
        Set-ItemProperty $p DisplayEnable 0 -Type DWord
    }
    Set-Content C:\elish\gpu\state.txt 'done'
    L "KMD installed, final mode $mode"
}

# ---- report ----
pnputil /enum-devices /class Display /drivers 2>&1 | ForEach-Object { L "  pnp| $_" }
sc.exe query elishrgpu 2>&1 | ForEach-Object { L "  sc| $_" }
sc.exe query qcpep 2>&1 | ForEach-Object { L "  sc| $_" }
if (Test-Path C:\Windows\elish-gpu-kmd.log) { Get-Content C:\Windows\elish-gpu-kmd.log -Tail 20 | ForEach-Object { L "  kmd| $_" } }
L 'gpufix done'
if ($state -eq 'install') {
    Note "GPU 驱动已装好。`r`n请长按电源键 10-15 秒关机（不要点重启），再运行 进入Windows.cmd 开机。`r`n开机后可以在 任务管理器 → 性能 里看 GPU。"
}
