# HG680KD 经典蓝白 BIOS Setup 实机验收

## 全屏版实机验收

2026-11-29（Asia/Shanghai）在 HG680KD 上通过 COM4 和 MS2131 验收。全屏版基于 `158030f` 的 `hg680kd-edk2-ami.uImage`。在同一台板子的 1920×1080 GOP 上，Setup 从 128×40 网格改为 **120×28**，字模由 **8×19** 放大为 **16×38**。

### 构建与 RAM 回读

通过 `scripts/remote.ps1` 使用临时 DPAPI 凭据连接 `hedc@ArchLinux-E5-Server`，在 `/home/hedc/hg680kd-mainline/out/edk2-ami-fullscreen.wc8BlqpY` 构建。使用固定 EDK II `fbe0805b2091393406952e84724188f8c1941837`、AArch64 GCC 14.2.0 和 `HG680KD_AMI_UI=TRUE`。BaseTools 303 项测试通过，DXE FV 剩余 3,552 字节。uImage 共 4,194,368 字节，保存在 `artifacts/edk2-ami-ui/hg680kd-edk2-ami-fullscreen.uImage`。[构建摘要](logs/edk2-ami-ui/fullscreen/build-summary.txt) · [SHA256SUMS](logs/edk2-ami-ui/fullscreen/SHA256SUMS)

| RAM 镜像 | SHA256 | U-Boot 实机回读 CRC32 |
| --- | --- | --- |
| `hg680kd-edk2-ami-fullscreen.uImage` | `c5eefaeb8976498b5fe33c78774aca08b6921421445ff9100ea451c7a95767a8` | `dda5425c` @ `0x01ffffc0` |
| `hg680kd-bl31-el2-tftp.bin` | `9d1db6900f4545114533204ce0ff0d35b69bf219061b064811064042cda4532c` | `50624a3b` @ `0x08020000` |

### 1080p60 画面

MS2131 实测有效区 1920×1080、总时序 2200×1125、AVI VIC 16、RGB 8 bpc。以固件报告的 148.500 MHz 像素时钟和接收器总时序计算，刷新率为 **60.000 Hz**。留档为 1920×1080 的 DirectShow 采集帧。[HDMI 接收器读数](logs/edk2-ami-ui/fullscreen/hdmi-signal.json)

GraphicsConsoleDxe 从 GOP 当前分辨率计算 `Scale = MAX(1, MIN(HorizRes / 960, VertRes / 540))`，逐像素整数倍复制字模。COM4 从同一组动态 PCD 注册对应网格，Setup 在进入页面和重绘前查询当前文本模式。实机主框从列 0 到 119、行 2 到 26，分栏按 66% 计算，在第 79 列绘制分隔线。标题、标签和快捷键分别位于行 0、1、27。横向网格宽度正好 1920 像素，顶部和底部各 8 像素与标题、快捷键栏同色。原尺寸截图确认四周无大面积灰边，主框和各字段对齐，Main、H/W Monitor、Chipset 和 Boot 的条目完整显示，无滚动和换行错位。低于 1920×1080 门槛时按公式回退到 8×19，板载 GOP 本轮只实测 1920×1080。

| 标签 | MS2131 实采 |
| --- | --- |
| Main | [main.png](logs/edk2-ami-ui/fullscreen/main.png) |
| H/W Monitor | [首帧](logs/edk2-ami-ui/fullscreen/hw-monitor.png) · [后续帧](logs/edk2-ami-ui/fullscreen/hw-monitor-later.png) |
| Chipset | [chipset.png](logs/edk2-ami-ui/fullscreen/chipset.png) |
| Boot | [boot.png](logs/edk2-ami-ui/fullscreen/boot.png) |

### 遥测、启动和存储边界

- H/W Monitor 的 TSENSOR 均值为 595–596，未校准温度为 **54.5–54.7 °C**。采样间虚拟 RTC 从 `00:00:22` 前进到 `00:00:26`。APLL FRAC / DIV 实读 `0x122AAAAA / 0x08001068`，数据显示 **1250 MHz (APLL)**。[实测数据](logs/edk2-ami-ui/fullscreen/verified.json)
- COM4 以 115200 8N1 独占，发送左右方向键序列，实测可在 Main、Advanced、Chipset、H/W Monitor 和 Boot 之间切换，并从 Boot 左退到 H/W Monitor 再右返。由 Boot 页按 Enter 直接启动 `HG680KD Linux 7.3.6 (EFI Stub)`。EDK II 在 EL2h 运行，Linux 四核在 EL2 启动，EFI runtime 可用，`ACPI20=0x7f2f4018`。Linux 落入内置 RAM shell，`/proc/partitions` 只有表头。本轮方向键通过 COM4 验证，实体 USB 键盘未单独测试。[串口摘录](logs/edk2-ami-ui/fullscreen/ram-serial.txt) · [Linux 运行态](logs/edk2-ami-ui/fullscreen/linux-runtime.txt)
- 复位前先通过 COM4 确认板子运行无磁盘的 RAM Linux，复位后截停 U-Boot。测试只使用易失 `setenv`、TFTP、RAM `crc32` 和 `bootm`，EFI Stub 从原 Kingston 启动 U 盘只读加载。全程未写入原启动 U 盘、未刷写 eMMC、未执行 `saveenv`，定制固件和测试命令均未访问 OTP。复位时板载引导程序按原有流程读取 eMMC。完整构建日志和串口原始数据在 `artifacts/edk2-ami-ui/fullscreen/`。[复测脚本](scripts/verify_edk2_ami_ui.py)

## 初版实机验收

验收日期为 2026-11-29（Asia/Shanghai）。基线为 `96145ed`，沿用已通过验收的 EndOfDxe、双路 xHCI、只读 USB 存储、静态 ACPI 和 Linux 7.3.6 EFI Stub。HG680KD 使用自己的固件标题和六标签布局。开机 Logo、GOP 初始化、xHCI 与 ACPI 源码保持原样。[EFI Stub 基线](EDK2-LINUX-EFISTUB-RESULTS.md)

### 构建与镜像

通过 `scripts/remote.ps1` 和临时 DPAPI 凭据在 `hedc@ArchLinux-E5-Server` 构建。远端工作目录为 `/home/hedc/hg680kd-mainline/out/edk2-ami-ui.XTyYepA5`，使用固定 EDK II `fbe0805b2091393406952e84724188f8c1941837`、AArch64 GCC 14.2.0 和 `HG680KD_AMI_UI=TRUE`。BaseTools 303 项测试通过。链接器报告 LTO 串行编译提示。固件仍为 4 MiB FD，打包后尺寸 4,194,368 字节。[构建脚本](scripts/build_edk2_mv320.sh) · [构建摘要](logs/edk2-ami-ui/build-summary.txt) · [SHA256SUMS](logs/edk2-ami-ui/SHA256SUMS)

| RAM 镜像 | SHA256 | U-Boot 回读 CRC32 |
| --- | --- | --- |
| `hg680kd-edk2-ami.uImage` | `da06ee1898ad543007bb5e277fd9e52c72a1038d56ad8c747a1f5832193fdb42` | `3a84f1a5` @ `0x01ffffc0` |
| `hg680kd-bl31-el2-tftp.bin` | `9d1db6900f4545114533204ce0ff0d35b69bf219061b064811064042cda4532c` | `50624a3b` @ `0x08020000` |

镜像与完整日志保存在本地归档 `artifacts/edk2-ami-ui/`。仓库包含实采截图、校验清单与串口摘录。

### HDMI 界面

MS2131 测得有效区 1920×1080、总时序 2200×1125、AVI VIC 16、RGB 8 bpc。固件报告像素及 TMDS 时钟均为 148.500 MHz，对应 60.000 Hz。截图来自 1920×1080 DirectShow 采集流。实采确认 128×40 字符网格、横向标签高亮、约 68/32 分栏、双线边框、右侧随选项更新的帮助，以及底部完整快捷键栏。[HDMI 接收器读数](logs/edk2-ami-ui/hdmi-signal.json)

| 标签 | MS2131 实采 |
| --- | --- |
| Main | [main.png](logs/edk2-ami-ui/main.png) |
| Advanced | [advanced.png](logs/edk2-ami-ui/advanced.png) |
| Chipset | [chipset.png](logs/edk2-ami-ui/chipset.png) |
| H/W Monitor | [首帧](logs/edk2-ami-ui/hw-monitor.png) · [后续帧](logs/edk2-ami-ui/hw-monitor-later.png) |
| Boot | [boot.png](logs/edk2-ami-ui/boot.png) · [标准 Boot Manager](logs/edk2-ami-ui/standard-boot-manager.png) |
| Save & Exit | [save-exit.png](logs/edk2-ami-ui/save-exit.png) |

### 硬件遥测

- TSENSOR 控制位于 PMC `0xf8a23028`。Setup 使用原厂和 Linux 驱动共用的 `0x72` 连续采样控制值，离开 Setup 或启动其他映像前恢复原控制值。四个原始字位于 `0xf8a23030/34/38/3c`，每字取 `[9:0]` 和 `[25:16]`。八个样本取整数平均，再按 `165 × (ADC − 132) / 808 − 40` 换算并保留一位小数。界面将无效采样标为不可用。由于本轮禁止 OTP 访问，采用未校准温度。[板级源码](src/hi3798mv320-thermal.c) · [原厂与 Linux 逆向证据](DVFS-THERMAL-REVERSE.md)
- 实机 CPU mux 为 `0x00060080`。APLL FRAC / DIV 为 `0x122AAAAA / 0x08001068`，因此 FBDIV=104、REFDIV=1、POSTDIV1=2、POSTDIV2=1，小数为 `0x2AAAAA / 2^24`。以 24 MHz 参考时钟计算，显示 **1250 MHz**。系统计时器实读 `CNTFRQ_EL0=24000000`。已知 `0x0C` 的 200 MHz 停泊档可识别。相邻 MV310 SDK 的晶振直通编码缺少 MV320 实机或寄存器定义佐证，未确认的来源显示原始选择值和不可用状态。[MV320 CRG 回读](src/crg-hi3798mv320-reset.c) · [MV310 SDK 时钟源分支](https://github.com/CM2003-CN/HiSTBLinuxV100R005C00SPC060-Hi3798MV310/blob/main/source/msp/drv/pm/pm_v200/clock_mpu.c)
- Main 与 H/W Monitor 通过 1 秒 UEFI 定时事件读取硬件和 `GetTime()`，更新 HII 字符串并只重绘变化的值。键盘和定时事件在同一等待循环中处理。日期与时间的修改先暂存，F10 确认后由 `SetTime()` 应用。平台使用 RAM 支持的虚拟 RTC，重启后以新会话时钟开始。
- 最终一轮的首个 TSENSOR 快照四字均为 `0x02570257`。采样期间平均 ADC 为 598–599，未校准温度为 **55.1–55.3 °C**。串口采集点的 RTC 从 `00:01:04` 前进到 `00:01:08`，APLL 持续显示 1250 MHz。两张相隔数秒的画面和串口增量重绘均保留。[实测数据](logs/edk2-ami-ui/verified.json)

### 按键、启动和存储边界

- COM4 以 115200 8N1 独占运行，验证了左右切页、上下移动、Enter、`+/-`、Esc 和 F10。Esc 退出后重新打开 Setup，已编辑的日期恢复原值。F10 确认后实测 `SetTime()` 返回成功并冷复位，截停 U-Boot 后重新 TFTP，两份镜像的 RAM CRC32 与首次一致。标准 Boot Manager 能打开并返回 Boot，内置 Shell 能启动并返回 Setup。Advanced 可读取 COM4 配置并恢复 115200 8N1。WinPE 选项通过实际 Kingston 文件存在性检查并注册。
- 固件端 Shell 的 `memmap -sfo` 检查 DDR 图覆盖 `0x00000000–0x7fffffff`，GOP scanout 保留 `0x07000000–0x077fffff`。两路 xHCI 均运行，USB 大容量设备报告只读。六份静态 ACPI 表按表头 Length 逐字节比对，全部与 EFI Stub 基线相同。[固件内存图](logs/edk2-ami-ui/memmap.csv) · [ACPI 比对](logs/edk2-ami-ui/acpi-baseline-comparison.txt)
- Boot 页直接启动已验收的 `HG680KD Linux 7.3.6 (EFI Stub)`。Linux 仍使用验证过的 Kingston 分区、外置 DTB 及 `acpi=off` 启动参数。两路 xHCI 均执行退出回调，四核在 EL2 启动。Linux 启用 EFI runtime 并报告 `ACPI20=0x7f2f5018`，根文件系统为内置 RAM 环境，`/proc/partitions` 无设备。[COM4 串口摘录](logs/edk2-ami-ui/ram-serial.txt) · [Linux 内存图与系统表项](logs/edk2-ami-ui/linux-runtime.txt)
- 测试只用易失 U-Boot 环境、TFTP、RAM CRC32 和 `bootm`，启动后只读访问 Kingston。未修改原 Linux 启动 U 盘，未刷写 eMMC，定制固件与测试命令均未访问 OTP，未执行 `saveenv`。COM4 在复位后截停原厂 U-Boot，未进入原厂系统。复位链路保留板载引导程序的既有 eMMC 读取与上电校准流程。
- 实体 USB 键盘按键待验收。现场暂时无法操作实体键盘，UEFI 诊断报告键盘协议实例为 0。WinPE 本轮验收至启动项注册。 [复测脚本](scripts/verify_edk2_ami_ui.py)
