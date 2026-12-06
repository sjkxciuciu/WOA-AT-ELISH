# 问题清单

分两部分：**已修好的问题**和**没解决 / 已知的问题**。按模块分组，括号里是当时的版本号，对应作者的开发记录。

---

## 一、已修好的问题

### 启动 / UEFI

1. **开关宏和结构体类型同名，编译出来的代码不对**（v153、v154）：宏把类型名替换掉了。现在开关宏一律另起名字。
2. **WinPE 报 0xc0000225，找不到 winload.efi**：用 wimlib 更新 WIM 之后，WIM 的 Boot Index 变回了 0。现在每次更新完都重新导出，并设置 `--boot`。
3. **WinPE 里执行 `wpeutil reboot` 会蓝屏**：改成在屏幕上提示用户长按电源键。
4. **只替换编译好的 DSDT.aml 不生效**：编译脚本每次都会从 asl 源码重新编译 DSDT。现在要么上传 asl，要么用现成的 aml 并且编译时不带 `--acpi`。
5. **完整 DSDT 下 WinPE 卡在转圈**（Windows 桌面正常）：WinPE 改用小 DSDT 的 UEFI 启动（pe14 / pe16），完整 DSDT 只用来进 Windows。
6. **自己做的精简 WinPE 第一屏卡死**：精简时删掉了 `\Windows\Boot`，恢复后正常。

### 一键安装包 / WinPE 脚本

7. **第 1 轮就弹框"arg.env 试图引用不存在的令牌"，一键包从没跑通过**：原因是 `call` 不会把 `.env` 文件当批处理执行。改为生成 `arg.cmd` / `gpt.cmd` 再 `call`。
8. **分块文件丢失**（W: 上只剩 part3）：每轮结束时没有把缓存写回磁盘，长按断电就丢了刚写的文件。现在每轮结尾都执行 `fsutil volume dismount W:` / `S:`。
9. **任务结果只取回第一行**：同样是 esp（FAT）的缓存没写回磁盘。任务末尾加了 `fsutil volume dismount S:`。
10. **DISM `/Add-Driver` 在这个 WinPE 里报 0x80004002**：改为离线写注册表（服务、Enum、Class 键）来绑定驱动。
11. **pnputil 装驱动失败**：平板没有 RTC，系统时间停在 2022 年，测试证书还没生效。现在一次性服务会先把时间调到当天。
12. **WinPE 镜像装不下（"PE IMAGE BAD"）**：用户态驱动带调试符号有 68 MB。现在打包前一律 `llvm-strip --strip-debug`（约 13.5 MB），未精简的版本另存一份。
13. **取日志时丢了 Wi-Fi 的 ETL 日志**：打包的文件超过 32 MB 上传上限。现在 ETL 放在最前面。

### 触控

14. 一段时间后触控失灵：加了看门狗，检测到控制器无响应就自动复位恢复（v7）。

### 蓝牙（elishbt）

15. **HCI_Reset 没有回应**：NVM 补丁改错了 tag。要改的是 tag 17（EDL_TAG_ID_HCI），之前改成了 tag 2（v3）。
16. **BthMini 启动前发的 GET_VERSION 被卡住**：PDO 队列原来受电源管理，改成不受电源管理（v4）。
17. **蓝牙适配器 4 秒后报超时失败**：HCI 事件被交给了读 ACL 数据的请求。现在按 READ_HCI 输入缓冲里的 `BTHX_HCI_PACKET_TYPE`，把事件和 ACL 分到两个队列（v11），蓝牙可以用了。
18. 能力声明改为 `ScoSupportHCIBypass`，并处理 QCA IBS 唤醒字节（FD / FC / FE）（v5、v6）。

### 屏幕亮度（elishbl）

19. **设备管理器代码 31（STATUS_INVALID_SECURITY_DESCR）**：带 SDDL 的设备对象必须有名字。加了 `WdfDeviceInitAssignName`。
20. 发布版关掉了 USB 调试用的 IOCTL（`ELISH_USB_DIAG` 默认不定义）。

### 电源管理（PEP）

**先尝试过高通 PEP 路线，后来放弃了。** 修好的问题：
21. PEPH 返回的硬件 ID 写的是 `DEV_05xx`，和设备 ID 对不上，报 0xC000000E。
22. 资源表用的是 AML VarPackage，驱动只认 Package。
23. 显示 RSC 只有 2 个 TCS，驱动要求 4 个，于是断言蓝屏。
24. cmd-db 里没有 9 路电源轨。

最后卡在时钟初始化和整机冻结上，改为自己写 PEP。**自己写的 PEP（v0.1 → v0.36）修好的问题：**
25. 敲 HFI 门铃会让整机复位（v0.25–v0.28）：找到根因后修好，v0.29 收到了 GMU 的第一次应答。
26. CORE_FW_START 没有回应（v0.30–v0.31）：解码了 GMU 日志，修好后完整的 HFI 启动流程全部得到应答（v0.32）。
27. 写 SECVID 寄存器时蓝屏（v0.34）：修好后 CP 执行了我们的第一条命令（v0.35）。
28. 2D 填充命令被 CP 吃掉了，但一个像素都没写（v0.36–v0.40）：逐步排查，其间加载了 zap shader，到 v0.41 第一次渲染成功。

### GPU 内核驱动（elishrgpu）

29. **pnputil 安装后约 1 秒整机复位**（W1）、**开机蓝屏**（W1c–W1e）：在日志里找到原因并修好（W1f）。
30. **代码 43**（W1f、W2b）：分析 dxgkrnl 后找到缺少的回调和能力，补上了。
31. **2–3 分钟后蓝屏 VIDEO_SCHEDULER_INTERNAL_ERROR（0x119）**：`DxgkCbSynchronizeExecution` 根本没有调用我们的例程，命令完成没有上报。修好后（W2b6）301 次用户态填充全部正确（W2b7）。
32. **GPU 地址转换故障**（W2b6）：修好页表映射。
33. **开机 / 桌面阶段蓝屏**（W1j / W1k）：离线分析找到根因，W1l 修好。

### GPU 用户态驱动（Mesa d3d10umd + zink + turnip）

34. **DWM 不接受只支持 11.0 的驱动**：DWM 要求功能级别 11_1（D1b-2d）。
35. 顶点缓冲区释放后仍被使用（use-after-free）（D1b-2e）。
36. **DWM 一直不用我们的 GPU**：elishumd.dll 没有版本资源（D1b-2f）；另外 `dxgiadaptercache.exe` 被我们的进程白名单挡住了（D1b-2g）。
37. **DWM 在 CloseAdapter 时退出，桌面黑屏**：系统进程里保留屏幕（D1b-3d），之后 DWM 能稳定运行。
38. zink 的 `curr_program` 问题和 tgsi_to_nir 的 SAMPLE 指令族（D1b-3f、D1b-4h）。
39. **桌面花屏**：提交顺序有竞争。经过 D1b-6x 到 6z9 的多轮排查，修好后不花屏，也流畅（静止 54–57 fps）。
40. **繁忙时掉帧**：turnip 每次提交都要等 GPU。改为异步提交（6z10），DWM 的 Flush 也不再等待（6z11），繁忙时从约 31 fps 提升到 44–49 fps。
41. **撕裂**：按扫描位置同步，加双缓冲翻转（DPU flip），并处理 GPU 缓存失效（D1b-6a–6c）。
42. **x64 程序走不了 GPU**：x64 的 Vulkan loader 会跳过和已有清单文件同名的 json（`elish_icd.json`），于是改名为 `elish_icd_x64.json`（S1c）。之后 x64 系统 D3D11 测试 51 项全部通过。
43. **ARM64X 转发 DLL 链接后不是 ARM64X**：直接用 lld-link `/noentry` 缺少 `_load_config_used`，改用 clang 加 `-Wl,-m,arm64xpe` 链接。

### GPU 驱动刷入包（gpu-flash-package）

44. 预检查时调用了 `getvar boot-esp`，会直接启动 Windows：删掉了这个预检查。
45. STOP 判断不区分大小写，会命中正常日志里的 "STOPPED"：改成区分大小写的 `-cmatch 'STOP:'`。
46. 非一键包安装的 Windows 找不到分区：按名字找不到时，逐个测试磁盘 0 的所有分区。
47. PEP 还没运行就启动显卡驱动：先确认 PEP 已绑定，并且本次开机写过日志，再装显卡驱动。
48. PEP 设备实例号和离线写入的不一致：自动把绑定复制到实际的实例键，下次开机再装。
49. 朋友的 UEFI 源码缺 `ElishBootTrace.h`：换成空的替代实现。

---

## 二、没解决 / 已知的问题

### 整机

1. **USB（Type-C）不可用**：控制器一启动（Run），整条总线就挂死，看门狗随后重启。
   - 已排除：时钟、主机模式、HCRST、SMMU 放行、内存地址高低。
   - 没有 root 过的安卓可以对照，**已暂停**。
2. **没有声音**：需要 ADSP 固件加载和高通音频驱动整套栈。
3. **没有摄像头**。
4. **必须冷启动**：GPU 的 GMU 只能冷启动。关机和回安卓都要长按电源键，不要点"重启"。
5. **需要测试签名**：驱动都是自签测试证书，Windows 会显示"测试模式"。
6. **平板没有 RTC**：每次开机系统时间都可能不对，不联网对时，证书校验会出问题。

### 安装 / 启动

7. **6 / 12 / 16 GB 的 UEFI 没在实机验证过**：内存布局是按 8 GB 推算的。
8. **朋友的 12 GB 平板进 WinPE 卡在第一帧转圈**：
   - 已排除：UFS 路径、单核、内存版本。
   - 原因未查明；底包和固件不同，是首要嫌疑。
9. 用 gpuv12 及之后带完整 DSDT 的 UEFI 启动 WinPE 会卡住，所以 WinPE 要用小 DSDT 的 UEFI。
10. 安装任务结束后，WinPE 有时不会自己回安卓（6z10、6z11 那两次），原因没查。
11. 调试用的任务脚本写死了分区偏移，换一台设备或重新分区后会停在 STOP（不会写入）。

### Wi-Fi

12. **2.4 GHz 比电脑弱 20–40 个百分点，并且时有时无；有些信号很强的网络始终搜不到**。5 GHz 正常。
    - 已排除：信道、地区码、DFS。
    - 换成小米原厂固件（W12）也一样。
    - 嫌疑：2.4 GHz 的天线 / 射频路径、板级数据（BDF）、蓝牙和 Wi-Fi 共存。
    - W13（PEP v0.37 把 QCA6390 的射频电源轨切到高功率模式）已经做好，还没测。
13. 5 GHz 速度曾经只有约 200 KB/s，没有系统地复测过。

### 触控

14. 出现过进系统约 5 分钟后触控失灵的报告（2026-10-29），原因没查清。

### GPU

15. **D3D9、D3D12 没有系统级驱动**：D3D12 只能用应用目录里的 vkd3d-proton。
16. **不支持 32 位程序**：没有 x86 用户态驱动。
17. **通过 System32\vulkan-1.dll 的 Vulkan 程序拿不到 GPU**：这个 loader 只有 ARM64 版本，需要做一个 ARM64X 转发。
18. turnip 还要用 `TU_DEBUG=sysmem,noubwc,nolrz`：GMEM、UBWC、LRZ 都没开，性能没有发挥出来。
19. 每帧的固定开销：GDI 镜像约 3.7 ms，全屏 blit 加等待约 4.2 ms。
20. 显卡驱动只在 Windows 11 22621 上开发过，依赖 22621 的 dxgkrnl 内部细节。

### GPU 驱动刷入包

21. 还没在任何平板上完整测试过，全新安装流程只能在朋友的平板上验证。
22. fgpu UEFI 固定把第 35 号分区当 ESP，换一台平板就找不到 Windows。
23. 驱动库里如果有高通的 qcdx / qcpep，可能先绑定新出现的 GPU0 / PEP0。
24. 全新安装要开两次机（PEP 实例号不一致时要开三次）。
25. 换回原来的 UEFI 之前必须先关闭 GPU 驱动（菜单 3），否则显卡驱动会在没有供电的情况下启动。
26. `gpufix.ps1` 发现系统时间早于 2026-12-06 时会把时钟调到这一天。
27. 每次运行都会在 `C:\elish\gpu-backup\` 新建一份备份，不会自动清理。
28. fgpu UEFI 的 `boot-trace` 诊断命令没有输出（用的是空的替代实现）。
