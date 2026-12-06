# 从安卓（或 fastboot）临时启动 fgpu UEFI 并进入已安装的 Windows。不刷任何分区。
# -Uefi：换一个 UEFI 镜像（相对本文件夹）
param([string]$Uefi = 'uefi\boot-elish-fgpu.img')
$Here = $PSScriptRoot
$PT = Join-Path $Here 'platform-tools'
$Adb = Join-Path $PT 'adb.exe'
$Fb = Join-Path $PT 'fastboot.exe'
function Fb([string[]]$a) { (cmd /c "`"$Fb`" $($a -join ' ') 2>&1" | Out-String).Trim() }
function FbVar($name) { $o = Fb @('getvar', $name); if ($o -match "${name}:\s*(\S+)") { $matches[1] } else { '' } }
function Quit($t) { Write-Host $t -ForegroundColor Red; Read-Host '按回车退出'; exit 1 }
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

if ($Here -match '\.zip\\' -or $Here -match '\\Temp\\') { Quit '请先把压缩包完整解压到一个文件夹，再从那里运行。' }
if ("$(& $Adb shell getprop sys.boot_completed 2>$null)".Trim() -eq '1') {
    if ("$(& $Adb shell getprop ro.product.device 2>$null)".Trim() -ne 'elish') { Quit '不是小米平板 5 Pro（elish），已停止。' }
    Write-Host '重启到 fastboot…'
    & $Adb reboot bootloader
} else {
    Write-Host '没检测到开机的安卓，等平板进入 fastboot（电源 + 音量下）…'
}
if (-not (Wait-Fb 120 'stock')) { Quit '没有进入 fastboot。' }
if ((FbVar 'product') -ne 'elish') { Quit 'fastboot 报告的机型不是 elish，已停止。' }
$img = if ([IO.Path]::IsPathRooted($Uefi)) { $Uefi } else { Join-Path $Here $Uefi }
if (-not (Test-Path $img)) { Quit "缺少文件：$img" }
Write-Host "临时启动 UEFI：$(Split-Path $img -Leaf)…"
$o = Fb @('boot', "`"$img`"")
if ($o -notmatch 'OKAY') { Quit "fastboot boot 失败：$o" }
if (-not (Wait-Fb 60 'uefi')) { Quit 'UEFI 没有出现（60 秒）。长按电源 10–15 秒回安卓后再试。' }
for ($i = 0; $i -lt 5; $i++) {
    $o = Fb @('getvar', 'boot-esp')
    if ($o -match 'boot-esp:' -and $o -notmatch 'FAIL') { break }
    Start-Sleep 2
}
if ($o -match 'FAIL') { Quit "UEFI 找不到 Windows 的 esp 分区：$o" }
Write-Host '正在进入 Windows。回安卓：长按电源 10–15 秒（关机也用长按，不要点重启）。' -ForegroundColor Green
Start-Sleep 5
