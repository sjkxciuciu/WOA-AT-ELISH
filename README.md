# 小米平板 5 Pro（elish，SM8250）Windows GPU 驱动刷入包 —— 脚本

这是 GPU 驱动刷入包里的**脚本部分**：电脑端的刷入/开机脚本，和 WinPE 里实际做安装的脚本。

> ⚠️ **还没有在任何平板上完整测试过。** 问题清单见 [BUGS.md](BUGS.md)。

## 这个仓库里没有的东西

下面这些不在仓库里：有的是高通 / 小米 / 微软的文件，只能个人使用；有的是体积太大。没有它们，脚本跑不起来：

| 路径（相对仓库根目录） | 内容 |
|---|---|
| `uefi\boot-elish-fgpu.img` | fgpu UEFI：朋友的 v182/v183 UEFI，ACPI 表换成带 PEP0 / GPU0 的 gpuv21 |
| `winpe\gpu.img` | WinPE 内存盘，`\elish\gpu` 里是驱动、固件和 `winpe-src` 里的脚本 |
| `platform-tools\` | Google 的 adb / fastboot |

## 文件

| 文件 | 在哪运行 | 作用 |
|---|---|---|
| `刷入GPU.cmd` → `flash-gpu.ps1` | 电脑 | 菜单：1 安装（画面交给 Adreno）/ 2 安装（画面留在基本显示）/ 3 关闭 GPU 驱动 / 4 只读日志 / 5 取回上次日志 |
| `进入Windows.cmd` → `boot-windows.ps1` | 电脑 | 临时启动 fgpu UEFI 并进入 Windows |
| `说明.txt` | — | 给使用者的中文步骤 |
| `winpe-src\startnet-gpu.cmd` | WinPE | 开机后启动 `gpu-install.cmd` |
| `winpe-src\gpu-install.cmd` | WinPE | 找 ESP 和 Windows 分区，先备份 SYSTEM / SOFTWARE / BCD，再离线写入 PEP、固件和显卡驱动，结果写到 `esp:\elish\result.txt` |
| `winpe-src\gpufix.ps1` | Windows 第一次开机（一次性服务） | 确认 PEP 已经运行，再导入测试证书、`devcon install` 显卡驱动、设置最终显示模式 |
| `winpe-src\elishpep.inf` | Windows | PEP（`ACPI\QCOM2519`）绑定的说明文件 |

## 流程

1. 电脑：`adb reboot bootloader` → `fastboot boot` fgpu UEFI → `getvar arg:M=<模式>` → `stage gpu.img` → `getvar ramdisk`。全程不刷任何分区。
2. WinPE：运行 `gpu-install.cmd`，完成后屏幕显示 `agent finished`。
3. 长按 电源 + 音量下进 fastboot，电脑再启动一次 UEFI，用 `get_staged` 取回日志，再用 `getvar boot-esp` 进 Windows。
4. 全新安装时，第一次进 Windows 由 `gpufix.ps1` 装好显卡驱动；之后长按电源键关机（冷启动），再开一次机，画面才交给 Adreno。

## 已知限制

- fgpu UEFI 固定找朋友那台平板的第 35 号分区作为 ESP。在别的平板上会找不到 Windows。
- 只在 Windows 11 22621 上开发过，显卡驱动依赖 22621 的 dxgkrnl 内部细节。
- 会打开测试签名。
