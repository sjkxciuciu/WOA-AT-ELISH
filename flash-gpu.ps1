# 小米平板 5 Pro（elish）Windows GPU 驱动刷入包。不刷任何分区。
# 平板临时启动 fgpu UEFI（朋友的 UEFI + GPU 用的 ACPI 表），再从 USB 启动一个 WinPE
# （winpe\gpu.img）：它把 GPU 驱动装进已有的 Windows（改之前先备份注册表和 BCD），
# 结果写到 esp 分区的 \elish\result.txt，电脑取回到 logs 文件夹。
param([string]$Uefi = 'uefi\boot-elish-fgpu.img')
$ErrorActionPreference = 'Continue'
$Here = $PSScriptRoot
$PT = Join-Path $Here 'platform-tools'
$Adb = Join-Path $PT 'adb.exe'
$Fb = Join-Path $PT 'fastboot.exe'
$UefiImg = if ([IO.Path]::IsPathRooted($Uefi)) { $Uefi } else { Join-Path $Here $Uefi }
$Pe = Join-Path $Here 'winpe\gpu.img'

function Say($t, $c = 'Gray') { Write-Host $t -ForegroundColor $c }
function Fb([string[]]$a) { (cmd /c "`"$Fb`" $($a -join ' ') 2>&1" | Out-String).Trim() }
function FbVar($name) { $o = Fb @('getvar', $name); if ($o -match "${name}:\s*(\S+)") { $matches[1] } else { '' } }
function Quit($t) { Say $t Red; Read-Host '按回车退出'; exit 1 }
function Wait-Fb([int]$sec, [string]$want) {
    for ($i = 0; $i -lt $sec / 2; $i++) {
        if ((cmd /c "`"$Fb`" devices 2>&1") -match 'fastboot') {
            $isUefi = (FbVar 'version-bootloader') -like 'elish-usb-*'
            if (($want -eq 'uefi') -eq $isUefi) { return $true }
        }
        Start-Sleep 2
    }
    $false
}
function To-Uefi {
    Say '临时启动 UEFI…'
    $o = Fb @('boot', "`"$UefiImg`"")
    if ($o -notmatch 'OKAY') { Quit "fastboot boot 失败：$o" }
    if (-not (Wait-Fb 60 'uefi')) { Quit 'UEFI 没有出现（60 秒）。长按 电源 + 音量下 进 fastboot 后重新运行。' }
}

Say '小米平板 5 Pro —— Windows GPU 驱动刷入包' Cyan
if ($Here -match '\.zip\\' -or $Here -match '\\Temp\\') { Quit '请先把压缩包完整解压到一个文件夹，再从那里运行。' }
foreach ($f in $UefiImg, $Pe, $Adb, $Fb) { if (-not (Test-Path $f)) { Quit "缺少文件：$f" } }

Say "`n选择要做的事：" Cyan
Say '  1  安装 / 更新 GPU 驱动，画面交给 Adreno（推荐）'
Say '  2  安装 / 更新 GPU 驱动，画面留在"基本显示"，GPU 只做渲染（选 1 黑屏时用）'
Say '  3  关闭 GPU 驱动（换回原来的 UEFI 之前必须先做这一步）'
Say '  4  只读日志，什么都不改'
Say '  5  只取回上一次留下的日志（上次取回失败时用）'
do { $c = (Read-Host '输入 1-5') -replace '\D', '' } while ($c -notin '1', '2', '3', '4', '5')
$Mode = @{ '1' = 'gpu'; '2' = 'render'; '3' = 'off'; '4' = 'log'; '5' = 'fetch' }[$c]

# 1. 进 fastboot
if ("$(& $Adb shell getprop sys.boot_completed 2>$null)".Trim() -eq '1') {
    if ("$(& $Adb shell getprop ro.product.device 2>$null)".Trim() -ne 'elish') { Quit '不是小米平板 5 Pro（elish），已停止。' }
    Say '重启到 fastboot…'
    & $Adb reboot bootloader
} else {
    Say '没检测到开机的安卓。请让平板进入 fastboot：长按 电源 + 音量下 10-15 秒（数据线保持连接）…' Yellow
}
if (-not (Wait-Fb 180 'stock')) { Quit '没有进入 fastboot。' }
if ((FbVar 'product') -ne 'elish') { Quit 'fastboot 报告的机型不是 elish，已停止。' }

# 2. 运行 WinPE
if ($Mode -ne 'fetch') {
    To-Uefi
    $arg = Fb @('getvar', "`"arg:M=$Mode`"")
    if ($arg -match 'FAIL' -or $arg -notmatch 'Finished') { Quit "传参失败：$arg" }
    Say '传送安装程序（约 550 MB，1-2 分钟）…'
    $o = Fb @('stage', "`"$Pe`"")
    if ($o -notmatch 'OKAY') { Quit "传送失败：$o" }
    Fb @('getvar', 'ramdisk') | Out-Null
    Say '平板正在运行安装程序（约 1-5 分钟）。等屏幕出现 "DONE" 和 "agent finished"，' Yellow
    Say '然后同时长按 电源键 + 音量下键 10-15 秒，进入 fastboot（数据线保持连接），脚本会自动继续。' Yellow
    Say '如果屏幕显示 STOP，拍下那几行发给作者。' Yellow
    Start-Sleep 30
    if (-not (Wait-Fb 1800 'stock')) { Quit '30 分钟内没等到 fastboot。' }
}

# 3. 取回日志
To-Uefi
$Logs = Join-Path $Here 'logs'
New-Item -ItemType Directory -Force $Logs | Out-Null
$Out = Join-Path $Logs ("gpu-{0}-{1:yyyyMMdd-HHmmss}.txt" -f $Mode, (Get-Date))
$o = Fb @('get_staged', "`"$Out`"")
if (-not (Test-Path $Out) -or (Get-Item $Out).Length -eq 0) {
    Fb @('reboot') | Out-Null
    Quit "没取回日志：$o"
}
Say "日志已保存：$Out （$((Get-Item $Out).Length) 字节）" Green
$txt = Get-Content $Out -Raw -Encoding Default
if ($txt -cmatch 'STOP:') { Say '日志里有 STOP：这次没有装成功。把日志发给作者。' Red }
elseif ($Mode -in 'gpu', 'render' -and $txt -match 'KMD: fresh') {
    Say '第一步完成。接下来：' Green
    Say '  1) 进 Windows（下面输入 y），等 5 分钟，桌面会出现"GPU安装结果.txt"。' Green
    Say '  2) 按里面说的做：长按电源键 10-15 秒关机（不要点重启），再运行"进入Windows.cmd"。' Green
} elseif ($Mode -in 'gpu', 'render') {
    Say 'GPU 驱动已更新。进 Windows 后就是新的设置。' Green
}

# 4. 进 Windows 或回安卓
$g = Read-Host "`n现在进 Windows 吗？（y = 进 Windows，直接回车 = 回安卓）"
if ($g -eq 'y') {
    $o = Fb @('getvar', 'boot-esp')
    if ($o -match 'FAIL') { Quit "UEFI 找不到 Windows 的 esp 分区：$o" }
    Say '正在进入 Windows。回安卓：长按电源 10-15 秒。' Green
} else {
    Fb @('reboot') | Out-Null
    Say '正在重启回安卓。' Green
}
Read-Host '按回车退出'
