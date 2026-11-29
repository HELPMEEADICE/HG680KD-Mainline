# HG680KD Linux 7.3.6 EFI Stub 验收

测试日期为 2026-11-29（Asia/Shanghai）。Linux EFI Stub 构建、蓝白菜单启动、EFI runtime、KVM 和列明的多媒体回归均通过。实体 IR 按键及 CEC 对端 ACK/RX 未测。一轮恢复中启动了原厂系统，因此全程 eMMC 零写入条件无法签核。

镜像、视频和完整原始日志保存在宿主机的本地归档 `artifacts/arm64-7.3.6-efistub/`。仓库中的实测链接指向校验清单、截图、结构化结果和日志摘录。

## 基线与构建

- Linux 基线 `arm64-7.3.6-cec-ir/boot.img` 的 SHA256 为 `34a3224bba3830022ba16093a60b90145d9913a22b34e2f9d64e679173804ca6`。远程基线构建目录为 `/home/hedc/hg680kd-mainline/out/arm64-7.3.6-cec-ir/clean.MydCuUeX`，内核、配置、DTB 和内置 initramfs 均在构建前按归档哈希复核。 [CEC/IR 基线](HDMI-CEC-IR-PLAN.md) · [EFI Stub 构建脚本](scripts/build_efistub_736.sh)
- EDK2 基线 `woa-round3/hg680kd-edk2-woa.uImage` 的 SHA256 为 `f9a2eaab4f246866208ebb85ed0ae1a423aa0f4592bc5e6f304128b768a9d9bf`。Linux 配置沿用固定 EDK II `fbe0805b2091393406952e84724188f8c1941837`、蓝白 FrontPage、双路 xHCI、只读 USB 大容量驱动、RAM 变量和 WoA ACPI 表。Linux 专用配置在 BDS 自动选择可移动介质之前打开 FrontPage。 [Round 3 基线](WOA-ROUND3-RESULTS.md) · [平台 BDS](edk2/Hg680kdPkg/Library/PlatformBootManager.c)
- 使用 `scripts/remote.ps1` 经受保护的 DPAPI 凭据连接 `hedc@ArchLinux-E5-Server`。Linux 修订版在 `out/arm64-7.3.6-efistub/clean.Z0iwCr1X` 的空 `O=` 目录以 AArch64 GCC 14.2.0 和 `CONFIG_WERROR=y` 编译，内核与 dtc 日志为零警告。`Image.efi` 是直接归档的 `arch/arm64/boot/Image`，验证为 AArch64 PE32+、Subsystem `0x0a`，入口 RVA `0x00bb78e4`。EDK2 也使用 AArch64 GCC 14.2.0，BaseTools 通过 303 项测试，固件链接日志有 GCC LTO 串行编译提示。 [内核与固件构建摘录](logs/edk2-linux-efistub/build-summary.txt) · [PE 检查](logs/edk2-linux-efistub/Image.efi.pe.txt)
- 启用了 `EFI`、`EFI_STUB`、`EFI_GENERIC_STUB`、`EFI_ARMSTUB_DTB_LOADER`、`DMI`、`SYSFB_SIMPLEFB` 和内建 `DRM_SIMPLEDRM`。原 CEC、IR、HDMI、AIAO、VPU 和 Lima 驱动仍为内建。`MODULES`、`MMC`、`MTD`、`USB_STORAGE`、`USB_UAS` 和 `ACPI` 均关闭。EFI 版 VDP 等待 sysfb 和 simpledrm 初始化，接管 G0 时释放 `0x07000000` 至 `0x07800000` 的 GOP aperture。该窗口继续由固件在 EFI 内存图中保留，Linux 仍通过 `cma=384M` 分配 CMA。 [配置差异](logs/edk2-linux-efistub/kernel-config.diff) · [VDP 补丁](patches/0023-drm-hi3798mv320-efi-gop-handoff.patch)

## 菜单与介质

`HG680KD Linux 7.3.6 (EFI Stub)` 是 FrontPage → Boot Manager 中的手动启动项。固件根据 Kingston 的 MBR 签名 `0x5845BFEB`、分区号和 LBA 定位文件系统，为 `\EFI\Linux\Image.efi` 生成完整的 UEFI 设备路径。该路径相当于单盘条件下的 `FS0:\EFI\Linux\Image.efi`。备用脚本位于同一目录，可在 Shell 切换到对应卷后执行 `\EFI\Linux\Startup.nsh`。 [备用脚本](scripts/Startup.nsh)

```text
dtb=\EFI\Linux\hi3798mv320-fiberhome-hg680kd-arm64.dtb acpi=off console=tty0 console=ttyAMA0,115200n8 earlycon=pl011,mmio32,0xf8b00000 clk_ignore_unused cma=384M ro
```

归档 DTB 与 CEC/IR 验收基线逐字节相同。`dtb=` 由 EFI Stub 从启动镜像所在 FAT32 卷读取。Linux 使用原内置 RAM 根文件系统。 [Linux EFI Stub 文档](https://www.kernel.org/doc/html/latest/admin-guide/efi-stub.html)

Windows 识别到 Kingston DataTraveler 3.0，序列号 `0E8369016DE7`，USB 实例 `08606E6B6610E391D717A12B`，容量 62,021,173,248 字节。仅向 `J:\EFI\Linux\` 写入 `Image.efi`、DTB 和 `Startup.nsh`。三个文件均读回匹配 SHA256，随后通过 PnP 安全弹出。 [Kingston 核验和回读日志](logs/edk2-linux-efistub/kingston-readback.txt)

| 归档文件 | 字节 | SHA256 | U-Boot 回读 CRC32 |
|---|---:|---|---|
| `Image.efi` | 19,925,504 | `0daa39029e06f68531fa9412efca67d1781ece6f43a2eb248affae8eba40c75d` | ESP 读取 |
| `hi3798mv320-fiberhome-hg680kd-arm64.dtb` | 9,440 | `5648ec6c7afdb59f41497c79f6156619b6728b191b3e153cdf50c7dc6f054677` | ESP 读取 |
| `hg680kd-edk2-linux.uImage` | 4,194,368 | `40da588d9c8b8701a31c072054af600a6f9e816ae9b1864a384441e17d897951` | `7aae2ed9`，`0x01ffffc0` |
| `hg680kd-bl31-el2-tftp.bin` | 2,097,152 | `9d1db6900f4545114533204ce0ff0d35b69bf219061b064811064042cda4532c` | `50624a3b`，`0x08020000` |

固件卷、内核配置和备用脚本的校验值也在归档清单中。 [SHA256SUMS](logs/edk2-linux-efistub/SHA256SUMS)

## COM4 实机

- 首轮冷启动通过 COM4 115200 8N1 独占截停原厂 U-Boot。两份镜像经 TFTP 装入 RAM 并回读 CRC32，`bootm 1ffffc0` 后 SEC 确认为非安全 EL2。两路 xHCI `0xf9890000`、`0xf98a0000` 均启动。COM4 从蓝白 FrontPage 进入 Boot Manager 并选中 Linux，BDS 从 Kingston 打开 `Image.efi`，EFI Stub 打开同卷的外置 DTB，随后两路 xHCI 执行 `ExitBootServices()` 回调，内核进入 BusyBox RAM 根。 [首轮 COM4](logs/edk2-linux-efistub/ram-serial.txt) · [启动脚本](scripts/boot_efistub_736.py)
- 内核报告 `EFI v2.7 by EDK II HG680KD`、`Remapping and enabling EFI services.`、`Machine model: FiberHome HG680KD (ARM64)`、`CPU: All CPU(s) started at EL2` 以及 `VHE mode initialized successfully`。四核在线，`/dev/kvm` 存在，EFI 的五项 `/chosen/linux,uefi-*` 属性存在，只读 efivarfs 能枚举 `BootCurrent`。固件宣告了 ACPI 2.0 表项，板级枚举来自 DT，Linux 未创建 ACPI 目录。DMI 支持已编入，固件本轮未提供可解析的 SMBIOS 表。 [首轮运行时、内存图和挂载](logs/edk2-linux-efistub/ram-serial.txt)
- 固件 GOP 为 1080p60 RGB8，G0 使用 `0x07000000`。内核先启用 `simpledrmdrmfb` 与 240×67 字符控制台，随后释放 GOP aperture 并切换到原生 VDP fbcon。EFI 内存图从 System RAM 中排除了 `0x07000000` 至 `0x07800000`，首轮 CMA 位于 `0x62c00000` 至 `0x7ac00000`，大小 384 MiB。首轮启动后，VDP underflow、fetch underflow 和 SMMU INTID 181 均为 0。 [首轮 COM4](logs/edk2-linux-efistub/ram-serial.txt)
- 首轮发现 Lima 先注册为 `card0`，原生 VDP 变为 `card1`。修订版把 Lima 注册安排在 VDP 释放 GOP aperture 并完成注册之后。第二次冷启动重复通过菜单、外置 DTB 和 EFI 交接，恢复了基线的 VDP `card0`、Lima `card1` 和 `renderD128`。 [首轮产物清单](logs/edk2-linux-efistub/first-pass.SHA256SUMS) · [修订版 COM4](logs/edk2-linux-efistub/ram-serial.txt)
- 修订版的 simpledrm 在 `0.493466 s` 启用 240×67 的 1080p60 GOP 控制台，`0.546306 s` 释放 GOP aperture，原生 VDP 在 `0.653282 s` 重新启用 240×67 fbcon。期间内核约 111 ms 使用 dummy console。MS2131 实采保存了可选菜单和同一画面内的接管日志。 [蓝白菜单](logs/edk2-linux-efistub/boot-manager.png) · [GOP 至 VDP 实采](logs/edk2-linux-efistub/gop-vdp-console.png)
- 更换 CH340 后，COM4 再次从菜单启动同一修订镜像并回读两份 RAM CRC32。只读 efivarfs 实读 64 位固件的 `BootCurrent=0x0002`，DT 列出了 EFI System Table 和完整内存图参数。四核在线且以 EL2 启动，KVM API 为 12，VGICv3 初始化成功。EL1 guest 完成 MMIO 退出并经 PSCI `SYSTEM_OFF` 结束。 [复验 COM4](logs/edk2-linux-efistub/ram-serial.txt) · [EFI runtime 和 KVM 实测](logs/edk2-linux-efistub/ram-serial.txt)

## 外设回归

- HDMI 依次通过 1080p60 → 2160p30 → 2160p60 → 1080p60 → 2160p60。五档的 AVI VIC 分别为 `16`、`95`、`97`、`16`、`97`，各检验 262/262 帧 SMPTE 色条。每档采集到 48 kHz 双声道 1 kHz 测试音，ALSA 每次输出 288,000 帧，XRUN 为 0。连续 PCM 的 576,000 帧在 `97→16→97` 切档期间维持同一流，XRUN 为 0。 [HDMI 和音频记录](logs/edk2-linux-efistub/acceptance.json)
- MPV 的 2160p60 Main10 两次均显示 1,080/1,080 帧，VDH IRQ 各增加 1,080，丢帧、missed vblank 和 detile 耗时均为 0。首次有 1 次 ALSA XRUN，使用验收脚本的 `--audio-stream-silence=yes` 重试后为 0。 [两次播放器实测](logs/edk2-linux-efistub/acceptance.json)
- 更换 CH340 后，原样重跑双 PP。PP0、PP1 和两路联合的离屏像素比对分别为 16/16、16/16 和 32/32，INTID 126 分别增加 32、32 和 64。Mesa Lima GLES 通过 60/60 帧，INTID 126 增加 180。JPGD 1080p 解码增加 1 次 INTID 129。独立 VDP 播放器的 Main10 跑完 1,080 帧，VDH、VDP、AIAO IRQ 分别增加 1,080、1,097 和 1,800，48 kHz PCM 输出 864,000 帧且 XRUN 为 0。 [媒体串口日志](logs/edk2-linux-efistub/media-serial.txt)
- H.264 1080p60 硬解和显示均完成 1,080 帧，丢帧与 missed vblank 为 0。MPEG-1 和 MPEG-2 的 1080p 样本各硬解 120 帧并通过参考像素比较。VENC 的 FFmpeg H.264 1080p 编码和 VDEC 回解各 120 帧，编码、解码 IRQ 分别增加 120，VENC SMMU fault 为 0。 [多媒体结果](logs/edk2-linux-efistub/acceptance.json)
- `/dev/cec0` 分配 Playback 逻辑地址 4，物理地址 `1.0.0.0` 与 HDMI VSDB 相符。Active Source 广播发送成功，AON INTID 179 为 `4 → 48 → 48`，硬件超时计数为 0。MS2131 上的拓扑仅见本机，定向帧为 NACK，对端 ACK 和有效接收帧未验证。 [CEC 日志](logs/edk2-linux-efistub/cec.txt)
- 模拟 HPD 低电平使 DRM 报告断开并清除 CEC 地址。初次恢复只读到 1080p 回退模式。媒体测试后复核，EDID 与 2160p 档位已恢复。再次模拟低电平和恢复，第一次重探测约 0.44 秒即读回 EDID 与地址 `1.0.0.0`，INTID 179 为 `57 → 58 → 65`，INTID 120 始终为 0。 [初次 HPD 日志](logs/edk2-linux-efistub/hpd-override.txt) · [HPD 复核](logs/edk2-linux-efistub/hpd-recheck.txt)
- 板载 IR 注册 `rc0`、`/dev/lirc0` 和 `/dev/input/event0`。NEC 键表 38/38 项与基线匹配，`0x1114` 改为 `KEY_DOWN` 后读回成功，并恢复 `KEY_UP`。三类 4 秒空闲采样为 0 个脉冲、0 个按键事件，INTID 79 为 `0 → 0`。现场无实体遥控器。 [IR 日志](logs/edk2-linux-efistub/ir.txt) · [CEC/IR 汇总](logs/edk2-linux-efistub/cec-ir-acceptance.json)
- VDP underflow 和 fetch underflow 各 17 个采样点均为 0，SMMU INTID 181 四核计数共 72 次采样均为 0。回归结束时 DMA-BUF 为 0 个对象、0 字节，CMA 已用页回到 3,217 页的预热基线，fbcon 恢复为 1080p60。 [最终内核与挂载](logs/edk2-linux-efistub/media-serial.txt) · [fbcon 状态](logs/edk2-linux-efistub/console-restored.txt)

## 存储边界与异常启动

宿主机对外部测试介质的写入仅发生在已核验的 Kingston FAT32 分区。原 Linux 启动 U 盘保持隔离，两份原始归档的 SHA256 复验吻合。成功的 RAM 启动只使用 U-Boot 易失环境、TFTP 装载、RAM CRC32 和 RAM 引导，Linux `/proc/partitions` 无设备，根为内置 initramfs。测试命令未刷写 eMMC、操作 OTP 或执行 `saveenv`。

原 CH340 失去发送控制后，一次恢复冷启动未截停原厂 U-Boot，串口记录了 eMMC 原厂内核及 Android 用户态启动。该次未发出任何测试写盘命令，原厂系统在断电前是否写入 eMMC 无法确认，因此全程 eMMC 零写入条件无法签核。用户更换 CH340 后恢复 COM4 控制，重新按 TFTP RAM 路径启动。 [异常启动日志](logs/edk2-linux-efistub/serial-recovery.txt) · [更换适配器后的启动](logs/edk2-linux-efistub/ram-serial.txt)
