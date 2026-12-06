# 小米平板 5 Pro（elish）一键安装 Windows 11（6 / 8 / 12 / 16 GB 内存、128 / 256 GB 存储通用）。
# 在电脑上运行。会清空安卓数据；Bootloader 须已解锁。
# 只用 fastboot boot（临时启动），不刷 boot 等启动分区；唯一改动的是
# LUN0 的分区表（userdata 缩小，新增 esp 和 win）以及这两个新分区的内容。
param([int]$AndroidGiB = 0, [string]$Country = '')
$ErrorActionPreference = 'Continue'
$Here = $PSScriptRoot
$PT = Join-Path $Here 'platform-tools'
$Adb = Join-Path $PT 'adb.exe'
$Fb = Join-Path $PT 'fastboot.exe'

function Say($t, $c = 'Gray') { Write-Host $t -ForegroundColor $c }
function Fb([string[]]$a) { (cmd /c "`"$Fb`" $($a -join ' ') 2>&1" | Out-String).Trim() }
function FbVar($name) { $o = Fb @('getvar', $name); if ($o -match "${name}:\s*(\S+)") { $matches[1] } else { '' } }
function Stop-Here($t) { Say $t Red; Read-Host '按回车退出'; exit 1 }
function Wait-Fastboot([int]$sec, [string]$want) {
    for ($i = 0; $i -lt $sec / 2; $i++) {
        if ((cmd /c "`"$Fb`" devices 2>&1") -match 'fastboot') {
            $v = FbVar 'version-bootloader'
            if ($want -eq 'uefi' -and $v -like 'elish-usb-*') { return $true }
            if ($want -eq 'stock' -and $v -notlike 'elish-usb-*') { return $true }
        }
        Start-Sleep 2
    }
    return $false
}
function Run-Round([int]$n) {
    Say "`n==== 第 $n / 3 轮 ====" Cyan
    $img = Join-Path $Here "uefi\boot-elish-v170-$Ram.img"
    Say '临时启动 UEFI…'
    Fb @('boot', "`"$img`"") | Out-Null
    Start-Sleep 12
    if (-not (Wait-Fastboot 60 'uefi')) { Stop-Here 'UEFI 没有出现。长按电源+音量下进 fastboot 后重新运行本脚本。' }
    $arg = Fb @('getvar', "`"arg:A=$AndroidGiB R=$n C=$Country`"")
    if ($arg -match 'FAIL' -or $arg -notmatch 'Finished') { Stop-Here "传参失败：$arg" }
    Say "传送第 $n 轮安装程序（约 1.8 GB，4 分钟左右）…"
    $o = Fb @('stage', "`"$(Join-Path $Here "winpe\oneclick$n.img")`"")
    if ($o -notmatch 'OKAY') { Stop-Here "传送失败：$o" }
    Fb @('getvar', 'ramdisk') | Out-Null
    Say "平板正在运行第 $n 轮。等屏幕出现 'agent finished'（第 1、2 轮会先显示 ROUND n DONE，第 3 轮是 ALL DONE），" Yellow
    Say '然后同时长按 电源键 + 音量下键 10–15 秒，进入 fastboot（数据线保持连接）。' Yellow
    Say '如果屏幕显示 STOP，记下那一行，按电源+音量下进 fastboot 后把内容告诉作者。' Yellow
    if (-not (Wait-Fastboot 3600 'stock')) { Stop-Here '一小时内没等到 fastboot。' }
}

Say '小米平板 5 Pro 一键安装 Windows 11' Cyan
if ($Here -match '\.zip\\' -or $Here -match '\\Temp\\') { Stop-Here '请先把压缩包完整解压到一个文件夹（比如 D:\elish），再从解压出来的文件夹里运行。' }
Say '注意：会清空安卓里的全部数据（照片、应用等）。请先备份。' Red
foreach ($f in 'uefi\boot-elish-v170-6g.img', 'uefi\boot-elish-v170-8g.img', 'uefi\boot-elish-v170-12g.img', 'uefi\boot-elish-v170-16g.img',
               'winpe\oneclick1.img', 'winpe\oneclick2.img', 'winpe\oneclick3.img', 'platform-tools\adb.exe') {
    if (-not (Test-Path (Join-Path $Here $f))) { Stop-Here "缺少文件：$f" }
}

# 1. 安卓：确认机型、内存
Say "`n请让平板开机进入安卓，打开 USB 调试并连接电脑…"
$ok = $false
for ($i = 0; $i -lt 120; $i++) {
    if ("$(& $Adb shell getprop sys.boot_completed 2>$null)".Trim() -eq '1') { $ok = $true; break }
    Start-Sleep 5
}
if (-not $ok) { Stop-Here '10 分钟内没检测到开机完成的安卓。' }
$dev = "$(& $Adb shell getprop ro.product.device 2>$null)".Trim()
if ($dev -ne 'elish') { Stop-Here "这不是小米平板 5 Pro（elish），而是 [$dev]，已停止。" }
$memKb = $(if ("$(& $Adb shell grep MemTotal /proc/meminfo 2>$null)" -match 'MemTotal:\s*(\d+)') { [int64]$matches[1] } else { 0 })
if ($memKb -lt 1000000) { Stop-Here '读不到内存大小（/proc/meminfo），已停止。' }
# 12 and 16 GB: their maps are not verified, 8g is safe (Windows sees 8 GB).  The 16g map
# failed on a 15.2 GB tablet (11-04): the 1.8 GB stage of round 1 timed out (USB error 121).
$Ram = if ($memKb -lt 6800000) { '6g' } else { '8g' }
Say "机型 elish，内存 $([math]::Round($memKb / 1MB, 1)) GB → 使用 $Ram 版 UEFI" Green

# 2. bootloader：确认解锁，读出可分配的空间
& $Adb reboot bootloader
if (-not (Wait-Fastboot 120 'stock')) { Stop-Here '没有进入 fastboot。' }
if ((FbVar 'product') -ne 'elish') { Stop-Here 'fastboot 报告的机型不是 elish。' }
if ((FbVar 'unlocked') -ne 'yes') { Stop-Here 'Bootloader 没有解锁，无法安装。' }
$total = 0
foreach ($p in 'userdata', 'esp', 'win') {
    $v = FbVar "partition-size:$p"
    if ($v -match '^0x[0-9a-fA-F]+$') { $total += [Convert]::ToInt64($v.Substring(2), 16) }
}
$totalGiB = [math]::Floor($total / 1GB)
if ($totalGiB -lt 64) { Stop-Here "可用空间只有 $totalGiB GiB，太小。" }
$maxAndroid = $totalGiB - 32
Say "可分配给安卓和 Windows 的空间共 $totalGiB GiB。" Green

# 3. 选择
while ($AndroidGiB -lt 32 -or $AndroidGiB -gt $maxAndroid) {
    $in = Read-Host "安卓要多少 GiB？（32–$maxAndroid，其余给 Windows；建议不超过 $([math]::Max(32, $totalGiB - 64))，这样 Windows 至少有 64 GiB）"
    $AndroidGiB = [int]($in -replace '\D', '')
}
if (-not $Country) {
    $Country = (Read-Host 'Wi‑Fi 地区两位代码（中国 CN、西班牙 ES、美国 US…，直接回车 = CN）').Trim().ToUpper()
    if ($Country -notmatch '^[A-Z]{2}$') { $Country = 'CN' }
}
Say "`n安卓 $AndroidGiB GiB，Windows 约 $($totalGiB - $AndroidGiB) GiB，Wi‑Fi 地区 $Country。" Cyan
Say '继续会改写分区表并清空安卓数据。' Red
if ((Read-Host '确认请输入 YES') -cne 'YES') { Stop-Here '已取消，什么都没改。' }

# 4. 三轮安装（第 1 轮改分区表）
Run-Round 1
# 只有第 1 轮真的改好了分区表（出现 esp 和 win）才擦数据；否则停下，什么都不擦。
$espSize = FbVar 'partition-size:esp'
$winSize = FbVar 'partition-size:win'
$udSize = FbVar 'partition-size:userdata'
$udOk = $udSize -match '^0x' -and [math]::Abs([Convert]::ToInt64($udSize.Substring(2), 16) - [int64]$AndroidGiB * 1GB) -lt 2MB
if ($espSize -notmatch '^0x' -or $winSize -notmatch '^0x' -or -not $udOk) {
    Stop-Here '第 1 轮没有完成（分区表里还没有 esp / win），安卓数据没有擦。长按电源回安卓，把平板屏幕上的内容告诉作者。'
}
Say "分区表已更新：esp $espSize，win $winSize" Green
Say '擦除安卓数据分区（userdata、metadata）…'
Say (Fb @('erase', 'userdata'))
Say (Fb @('erase', 'metadata'))
Run-Round 2
Run-Round 3

# 5. 回安卓
Say "`n安装完成。重启进安卓（第一次开机约 4 分钟）…" Green
Fb @('reboot') | Out-Null
Say '以后进 Windows：运行同目录的 进入Windows.cmd。回安卓：长按电源 10–15 秒。' Green
Read-Host '按回车退出'
