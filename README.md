# 小米平板 5 Pro（elish，SM8250）Windows 11 ARM64 移植

这个仓库收录移植过程中**我们自己写的源码**：UEFI 上的改动、电源驱动（PEP）、Adreno 650 显卡驱动（内核态加用户态）、触控、蓝牙和亮度驱动，以及刷机、安装和调试脚本。还附带整个系统的问题清单。

> 用法：安卓照常开机；电脑用 `fastboot boot` 临时启动 UEFI，再进 Windows。**全程不刷 boot 等分区。**
> 只装 Windows 时要改一次分区表，把 userdata 切出 esp 和 win 两个分区。

问题清单（已修好的和没解决的）见 [BUGS.md](BUGS.md)。

## 各部分现状（2026-12-06）

| 部分 | 状态 | 源码 |
|---|---|---|
| 启动 | ✅ 电脑用 `fastboot boot` 临时启动 UEFI（基于 Renegade edk2-msm），再执行 `getvar boot-esp` 进 Windows | `uefi/` |
| Windows | ✅ Windows 11 Pro 22H2（22621），装在从 userdata 切出来的 esp / win 分区上，和安卓双系统 | `tools/dualboot/` |
| 一键安装包 | ✅ 在作者的 8 GB 平板上完整装过一次。6 / 12 / 16 GB 的 UEFI 是推算出来的，没验证过 | `tools/dualboot/oneclick`、`gptsplit` |
| 触控 | ✅ 可用（NT36523 SPI，带看门狗自动恢复） | `touch/` |
| 蓝牙 | ✅ 可用（QCA6390 UART HCI，带 IBS 处理和固件下载） | `bluetooth/` |
| Wi-Fi | ⚠️ 能连网（QCA6390 PCIe，用微软签名的 ARM64 驱动），但 2.4 GHz 偏弱，部分网络搜不到 | `uefi/`（PCIe 初始化）、`tools/dualboot/wifi` |
| 屏幕亮度 | ✅ 可调（KTZ8866 背光芯片，走 I2C），需要带 BKL0 设备的 UEFI | `backlight/` |
| 电源管理（PEP） | ✅ 自己写的 SM8250 PEP，替换了高通的 qcpep；负责 GPU 上电和 GMU 启动 | `pep/` |
| GPU | ✅ 桌面（DWM）跑在 Adreno 650 上，任务管理器能看到 GPU；x64 程序的 D3D10 / D3D11 自动走 GPU | `gpu-kmd/`、`gpu-mesa/`、`gpu-flash-package/` |
| USB（Type-C） | ❌ 不可用：控制器一启动整条总线就挂死，已暂停 | — |
| 声音 | ❌ 没做（需要整套 ADSP 音频栈） | — |
| 摄像头 | ❌ 没做 | — |

## GPU 软件栈

```
应用 / DWM ──D3D10/11──> elishumd.dll（ARM64X 转发：_arm64 原生 / _x64 给模拟运行的 x64 程序）
                           = Mesa d3d10umd + zink
                              └─Vulkan─> turnip（Mesa freedreno），新增 WDDM 后端 tu_knl_wddm.cc
                                          └─D3DKMT─> elishrgpu.sys（自己写的 WDDM 2.0 内核驱动：显示 + 渲染）
                                                       └─> Adreno 650（由 PEP 上电并启动 GMU、加载 SQE / zap）
```

- DXVK、vkd3d-proton 是放在应用目录里用的，不走系统自动路径。
- 系统还没有 D3D9 / D3D12 用户态驱动，也不支持 32 位程序，详见 BUGS.md。

## 目录

| 目录 | 内容 |
|---|---|
| `uefi/edk2-msm/` | 我们在 edk2-msm 源码树里加的文件，全部以 `Elish*` 开头：<br>• `ElishUsbImages.h`：fastboot 扩展命令，如 boot-esp / stage / ramdisk / get_staged / sosi / arg<br>• `ElishPcie.h`：PCIe0 和 SMMU 初始化<br>• `ElishBtUart.h`、`ElishNt36Spi.h`、`ElishPmic.h` 等探测代码<br>• 另有 `elish.dsc` / `elish.fdf.inc` |
| `uefi/gpuv13/` | gpuv13 的 `ElishUsbImages.h` 和生成它的脚本：自己解析 SMEM，填入 SOSI，并加了 pick / put-pe / boot-pe |
| `pep/` | 自己写的 PEP `qcpep8250.sys`（KMDF），绑定 `ACPI\QCOM2519`，包含 GMU 启动、HFI、CP 启动、GPU SMMU |
| `gpu-kmd/` | WDDM 内核驱动 `elishrgpu.sys` 的源码和 INF |
| `gpu-mesa/` | 改过的 Mesa 26.2.7 文件（MIT，路径和上游一致）、ARM64X 转发 DLL、编译配置 |
| `gpu-flash-package/` | 单独的 GPU 驱动刷入包（用朋友的 UEFI），说明见该目录 |
| `touch/` | NT36523 触控驱动，基于 MIT 许可的开源触控驱动修改 |
| `bluetooth/` | `elishbt.sys`：QCA6390 的 UART HCI 传输驱动 |
| `backlight/` | `elishbl.sys` 和 `brightness.c`（亮度滑块） |
| `tools/winpe/` | 生成 WinPE 内存盘（GPT + FAT），以及离线修改 BCD 和注册表的脚本 |
| `tools/dualboot/` | 分区切分 `gptsplit`、一键安装包、WinPE 任务（agent / jobs）、触控 / 蓝牙 / Wi-Fi 的安装和诊断脚本 |

## 仓库里没有的东西

下面这些没有放进仓库，自己编译或刷机时要另外准备：
- 高通 / 小米 / 微软的文件，只能个人使用：
  - GPU 固件、Wi-Fi / 蓝牙固件；
  - 高通 Windows 驱动包；
  - 原厂 DTB 和 ACPI 表（DSDT 取自其它 SM8250 设备的公开资料，改过后用于 elish）；
  - WinPE / Windows 镜像。
- 编译好的二进制：UEFI 镜像、驱动 `.sys`、DLL、内存盘。
- 测试签名证书和私钥：驱动用自签测试证书签名，需要在 Windows 里打开测试签名。
- 脚本里的本地路径写成了 `<ROOT>`（原来的工作目录）或 `D:\win11arm\...`，使用前要改成你自己的路径。

## 致谢 / 原作者

这个移植用到或参考了下面这些项目和作者的成果：

| 项目 / 作者 | 用在哪里 |
|---|---|
| [Renegade Project / edk2-msm](https://github.com/edk2-porting/edk2-msm) | UEFI 的基础源码树（BSD-2-Clause） |
| 朋友的 elish UEFI（v182 / v183） | GPU 刷入包用的 fgpu UEFI：内存识别、ESP 查找、USB 修复 |
| [Mesa](https://gitlab.freedesktop.org/mesa/mesa)（freedreno / turnip、zink、d3d10umd） | GPU 用户态驱动和 Vulkan 驱动的基础（MIT） |
| Gustave Monce、[theR4K/SynapticsTouch](https://github.com/theR4K/SynapticsTouch)、Bingxing Wang | 触控驱动的基础（MIT） |
| [DXVK](https://github.com/doitsujin/dxvk) | D3D8–11 转 Vulkan（zlib） |
| [vkd3d-proton](https://github.com/HansKristian-Work/vkd3d-proton) | D3D12 转 Vulkan（LGPL-2.1） |
| [Khronos Vulkan-Loader](https://github.com/KhronosGroup/Vulkan-Loader) | Vulkan loader（Apache-2.0） |
| [utmapp/viogpu-wddm](https://github.com/utmapp/viogpu-wddm) | ARM64X 用户态驱动的做法参考 |
| Silicium 项目的 SM8250 ACPI 资料 | DSDT 参考（只在本地使用，没有放进仓库） |
| Linux 内核（msm/adreno、btqca、pcie-qcom、arm-smmu、gcc-sm8250 等） | 硬件初始化流程参考 |

## 许可

- 来自上游的文件保留各自原来的许可：Mesa 和触控驱动是 MIT，edk2-msm 是 BSD-2-Clause。
- 其余文件还没有指定许可。
