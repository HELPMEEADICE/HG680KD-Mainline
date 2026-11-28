# HG680KD WoA Round 3 实测记录

2026-11-29。延续 [Round 2 ARM64 WinPE 10.0.26100.1](WOA-ROUND2-RESULTS.md) 的 Kingston 启动介质和板级配置。纯 RAM 启动、图形桌面和 CPU-Z ARM64 实测通过。任务管理器未显示窗口，Explorer++ 启动时系统失去响应，Round 3 按现场指示结束。

## EDK II 纯 RAM 固件

采用 Round 2 验证过的补丁。`PlatformBootManagerBeforeConsole()` 在板级 xHCI、存储及 GOP 设备连接完成后，向 `SecurityStubDxe` 发出标准 `EndOfDxe` 事件，随后由 BDS 交接 AA64 外部镜像。EL1h／EL2h 入口、2 GiB DDR 映射、`0x07000000` 起的 8 MiB GOP 保留区、静态 ACPI 和双路 xHCI 均沿用原平台内容。 [平台实现](edk2/Hg680kdPkg/Library/PlatformBootManager.c) · [Round 2 补丁](logs/woa-round2/end-of-dxe.patch)

使用 `scripts/remote.ps1` 连接远程构建主机，在 `/home/hedc/hg680kd-mainline/source/woa-round3-20261129` 用固定 EDK II `fbe0805b2091393406952e84724188f8c1941837` 和 `HG680KD_WOA_ROUND1=TRUE` 构建。DXE FV 剩余 3,560 字节。 [远程构建摘录](logs/woa-round3/firmware-build.txt)

| 产物 | 字节数 | SHA256 | 宿主机 CRC32 |
| --- | ---: | --- | --- |
| `hg680kd-edk2-woa.uImage` | 4,194,368 | `f9a2eaab4f246866208ebb85ed0ae1a423aa0f4592bc5e6f304128b768a9d9bf` | `2dc332f2` |
| `hg680kd-bl31-el2-tftp.bin` | 2,097,152 | `9d1db6900f4545114533204ce0ff0d35b69bf219061b064811064042cda4532c` | `50624a3b` |

完整 TFTP BL31 由 Round 2 已验收的 256 KiB EL2h RAM 覆盖层与已归档原厂副本的零填充尾部组成。启动脚本只对 `0x08020000` 和 `0x01ffffc0` 执行 TFTP 传输及 U-Boot RAM 回读校验。固件、WIM 和完整日志在宿主机工作区的 `artifacts/woa-round3/`。 [COM4 脚本](scripts/woa-round3/boot-ram.py)

## Kingston 增强镜像

介质由 USB 序列号 `0E8369016DE7`、Windows USB 实例 `08606E6B6610E391D717A12B`、容量 62,021,173,248 字节、MBR 签名 `0x5845BFEB`、从 LBA 2048 开始的唯一 FAT32 分区共同确认。保留宿主机上的 Round 2 WIM 副本，定制工作副本经 DISM `/Unmount-Image /Commit /CheckIntegrity` 和 7-Zip 解包校验。两份 AA64 EFI 入口和 BCD 的 SHA256 仍与 Round 2 一致。只替换 Kingston 的 `sources\boot.wim`，使用写透写入、读回 SHA256 和 PnP 安全弹出。 [Kingston 回读及弹出记录](logs/woa-round3/kingston-readback.txt)

| WIM | 字节数 | SHA256 |
| --- | ---: | --- |
| Round 2 备份 | 329,040,404 | `e0e56ef4c1f10ef06b622db5f93672df78a6b82782612ff8ed4dee52feb12a56` |
| Round 3 首版，Index 1，ARM64 `10.0.26100.1` | 355,667,689 | `992a7f4eb1e2a0e723690b281156564f2147ba7265cd7456882b656a90245752` |
| Round 3 修订版，Index 1，ARM64 `10.0.26100.1` | 356,893,866 | `b6f1d298d8dd9d709ba212b51d5ae2faf67657fe82b2db10253ff0108cafca38` |

- CPU-Z ARM64 `1.06` 来自 CPUID 官方 ZIP。ZIP SHA256 `0a934844b41f24b0679ce6e0af7e6ef82f76f7078cae8f04a420d0653a43976b` 与 CPUID 一致。`cpuz_arm64.exe` 为 `0xAA64`，签名有效。 [CPUID 下载](https://www.cpuid.com/downloads/cpu-z/arm64/cpuz-arm64_1.06.zip)
- Explorer++ `1.5.0.2861` 来自项目官方 ARM64 开发版 ZIP。ZIP SHA256 `aed8989a0ffefc7b0654bbea1d5585b0bf5fe6c81a109961548315ce35029c10`，`Explorer++.exe` 为 `0xAA64`。配套 Win32 启动器 `WoaDesktop.exe` 也是 `0xAA64`，修订版 15,360 字节。它绘制壁纸、任务栏和三个启动入口，任务栏保留后台命令提示符入口。`Users\Public\Desktop` 中有三份 `.lnk`。 [Explorer++ 官方发行地址](https://github.com/derceg/explorerplusplus#arm64) · [桌面源码](scripts/woa-round3/desktop.c) · [启动脚本](scripts/woa-round3/startnet.cmd)
- 只读挂载 Windows 11 IoT Enterprise LTSC 2024 Evaluation ARM64 `10.0.26100.1742` 的 `install.wim` Index 1。ISO 的实测 SHA256 为 `3dcdba9c9c0aa0430d4332b60c9afcb3cd613d648a49cbba2d4ef7b5978f32e8`。`Taskmgr.exe`、`mmc.exe` 均为 `0xAA64`，已注入 `devmgmt.msc` 及供体内实有的资源。任务管理器的嵌入式 Microsoft Authenticode 签名有效。英文 ISO 缺少目标应用对应的 `zh-CN` 资源，应用资源使用 `en-US`。 [微软 ISO 下载页](https://www.microsoft.com/en-us/evalcenter/download-windows-11-iot-enterprise-ltsc-eval) · [注入文件哈希清单](logs/woa-round3/wim-payload.csv)
- 微软评估中心的校验 PDF 所列 ARM64 英文 ISO 哈希与本次实际下载的 `26100.1742` 文件不同。本文记录实际 ISO 哈希和提取文件的独立校验结果。 [微软校验 PDF](https://cdn-dynmedia-1.microsoft.com/is/content/microsoftcorp/microsoft/final/en-us/microsoft-brand/documents/Windows11IoTEnterpriseLTSC2024EvalHashValues.pdf)
- 通过 AA64 PE 常规和延迟导入及 WinPE API Set 映射扫描 23 个根程序与新增 DLL。20 个供体 PE 文件进入 WIM，常规导入缺失 DLL 和直接导出缺项均为零。保留现有 `xmllite.dll` 与 WinSxS Common Controls v6。Direct3D、PDH 和 MMC 组件按扫描补齐。部分多媒体、合成和 AppModel 路径仍存在可延迟导入项。宿主 Windows 10 `19045` 上的 ADK DISM 在跨架构 ARM64 离线组件服务初始化时返回错误 87。这个 WIM 沿用基础 WinPE 组件，未加入 WMI、Scripting 或 NetFx 可选组件。 [PE 导入扫描](logs/woa-round3/pe-import-summary.txt)

## 板端验收

COM4 以 115200 8N1 独占捕获冷启动。U-Boot 在 `0x08020000` 回读 BL31 CRC32 `50624a3b`，在 `0x01ffffc0` 回读固件 CRC32 `2dc332f2`。SEC 确认为非安全 EL2h。BDS 经 `0xf98a0000` 的 xHCI 启动 MBR 签名 `0x5845BFEB` 的 Kingston，`BOOTAA64.EFI` 在 EndOfDxe 后获准加载。两个入口在宿主机读回的文件完全相同，本次 BDS 实机执行的是 `BOOTAA64.EFI`。 [COM4 摘录](logs/woa-round3/ram-serial.txt)

文本终端释放 COM4 后，由 WinDbg 独占接管。首版在 03:47:13 连入 ARM64 Boot Manager，03:47:55 与 03:48:04 连入 Winload，03:48:07 连入 ARM64 内核 `26100.1.arm64fre.ge_release.240331-1435`。MS2131 读到 1920×1080、2200×1125 总时序、AVI VIC 16、RGB、GCP 8 bpc。信号为 1080p60 RGB8，采集卡向宿主机提供 1080p30 画面。 [WinDbg 摘录](logs/woa-round3/windows-kd.txt) · [MS2131 信号快照](logs/woa-round3/desktop-hdmi-signal.json)

首版在 WinPE 进入用户态后持续停在 `wpeinit`，没有显示退出码。现场重插直连 OTG 的键盘后现象仍在。03:53:18 重新连接 KD，内核报告 `MP (4 procs)`。收到断入事件后，串口传输在读取诊断数据时丢失，未取得阻塞线程堆栈。随后现场断电，将 Kingston 插回宿主机。 [首版卡住现场](logs/woa-round3/wpeinit-first-stall.png)

修订版在后台运行 `wpeinit` 并跳过 WinPE 联网初始化。桌面等待 `ACPI\HISI0320\0` 与 `\1` 的设备节点都已启动且无问题。45 秒仍无法确认时显示桌面及 USB 等待状态，控制台继续保留初始化输出。WIM 重新提交且通过完整性检查。 [启动器源码](scripts/woa-round3/desktop.c) · [Microsoft EnableNetwork 文档](https://learn.microsoft.com/en-us/windows-hardware/customize/desktop/unattend/microsoft-windows-setup-enablenetwork)

修订版再次经 Kingston 冷启动，串口复现两份 RAM CRC32、`SEC: EL2` 和 EndOfDxe 后 AA64 加载。03:58:47 连入 ARM64 内核。04:00 MS2131 实采到壁纸、底部任务栏、任务管理器、CPU-Z、文件管理器图标及命令提示符按钮。桌面未触发 USB 等待提示，启动时双路 `HISI0320` 的设备节点已按程序检查通过。 [桌面实采](logs/woa-round3/desktop.png)

| 验收项 | 观察结果 |
| --- | --- |
| OTG 键鼠与专用口 Kingston | 实采到实体鼠标移动、点击图标和切换 CPU-Z 页签。现场用键盘输入 `taskmgr -d`。专用口完成 Windows 引导。WinPE 用户态下的 `C:` 读盘和 `wpeinit` 退出码未获取。 |
| CPU-Z ARM64 CPU 页 | 显示 4 核 4 线程、`4× ARM Cortex-A55 @ 1.25 GHz`，实采约 1250.03 MHz。L1 数据和指令缓存分别显示 `4×32 KB`，L2 显示 `4×512 KB`，缓存拓扑未经独立核对。板型为 Hi3798MV320，Cortex-A55 和约 1.25 GHz 与项目基线一致。 [CPU 页](logs/woa-round3/cpu-z-cpu.png) · [板型](README.md) · [CPU 时钟回读](DVFS-THERMAL-REVERSE.md) |
| CPU-Z ARM64 Memory 页 | 显示 `1 GBytes`，内存类型、通道、频率留空，无法用该页确认 2 GiB 物理容量。 [Memory 页](logs/woa-round3/cpu-z-memory.png) |
| 原生任务管理器 | 点击桌面入口后未采到窗口。现场输入 `taskmgr -d` 后仍未见窗口或报错。四核波形、实时利用率及可用内存未验收。 |
| Explorer++ | 现场报告启动时系统卡死，未完成浏览 `X:`、`C:`、拖动窗口及文件操作。未取得足以定位卡死原因的诊断数据。 |

测试盘只使用经身份验证的 Kingston，原 Linux 7.3.6 SanDisk 保持物理隔离。板端启动用易失 U-Boot 环境、TFTP RAM 写入、RAM CRC32 和 RAM 引导，未执行 eMMC、OTP 或 `saveenv` 操作。现场报告 Explorer++ 启动后卡死，按指示结束测试并关闭宿主端串口调试与采集进程。
