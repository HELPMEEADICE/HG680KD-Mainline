# HG680KD（Hi3798MV320）EDK II 第 1 阶段

目标是在 COM4 上从原厂 U-Boot 纯 RAM 启动 AArch64 EDK II 和内置 UEFI Shell，并用实机日志核对 BL33 交接、内存映射和复位。

## BL33 交接

| 路径 | 非安全世界入口 | 依据 |
| --- | --- | --- |
| 原厂 U-Boot 2022.07 → 原厂 BL31 → BL33 | AArch64 EL1h，`SPSR_EL3=0x3c5`，DAIF 全屏蔽 | 原厂 U-Boot AArch32 Secure SVC/Monitor 构造 BL33 参数，经 warm reset 进入 AArch64 EL3。BL31 设置 `SCR_EL3.NS=1`、`RW=1` 后 `eret`。USB Linux 7.3.6 实机报告四核 EL1，KVM 报 `HYP mode not available`。 |
| 原厂 U-Boot → 已验收的 BL31 RAM 版 → BL33 | AArch64 EL2h，`SPSR_EL3=0x3c9`，DAIF 全屏蔽 | RAM 版使用同一原厂 BL31 前缀，交接前更新 BL33 的 SPSR。Linux 7.3.6 四核 EL2、GIC 维护和虚拟化定时器中断、KVM guest 均已有日志。U-Boot 在修改发生前仍打印 `0x3c5`。 |

原厂 BL31 为 `lts-v2.8.6(release):98d5f24`，入口 `0x08020000`。`fa236592` 是物理区间 `[0x08020000,0x08060000)` 的 U-Boot RAM CRC32。完整原厂 ATF 2 MiB 的 SHA256 为 `72b2f15f68537c899222d691f8fa6ad8fa18055a8b77792fdc224bed1b9d56bf`。BL31 RAM 版的对应 256 KiB SHA256 为 `5dd85cb1c7420d145d029546de9ba1fbca5fa40060eb2e8de7633feb58fe940e`，CRC32 为 `33869343`。

U-Boot 把指向参数的两个 64 位值放在物理地址 `0x0` 和 `0x8`。AArch64 `bootm` 对本镜像预期传入 `x0=0`、`x1=ih_ep`、`x2=ih_size`。SEC 独立于这组参数，先采样 `CurrentEL`、入栈 SP、DAIF 和本级 `SCTLR_ELx`，然后使用自管的 16 字节对齐 SP_ELx 和 VBAR。交接要求 `SCTLR.M=C=0`，记录 I 位并由 SEC 重新建立 I-cache 状态。进入 PrePi 后，页表只恒等映射测试 RAM 和三段必需的 Device MMIO。SEC 异常日志包含 vector、ESR、ELR 和 FAR。

[ARM64 交接反汇编](ARM64-HANDOFF.md) · [USB Linux 7.3.6 验收](logs/539-usb-7.3.6-full.txt) · [KVM EL2 实机日志](logs/498-qemu-kvm-ram-boot-final.txt)

## DDR 与分配边界

下表地址均为半开区间。U-Boot `bdinfo` 和 Linux DTS 给出的物理 DDR 为 `[0x00000000,0x80000000)`（2 GiB）。U-Boot 的 DDR free 报告从 `0x01000000` 开始。

| 物理区间 | 使用者或限制 |
| --- | --- |
| `[0x00000000,0x01000000)` | 首地址交接参数、U-Boot 栈 `0x004fbec0`、重定位地址 `0x00b0c000`、TLB `0x00bf0000` 等。 |
| `[0x053e0000,0x05be0000)` | 8 MiB 固件日志，DT `no-map`。 |
| `[0x063dc000,0x063e0000)` | 16 KiB 崩溃日志，DT `no-map`。 |
| `[0x08000000,0x08400000)` | 4 MiB ATF 隔离窗口。BL31 装载起点 `0x08020000`，预读原厂镜像 2 MiB。 |
| `[0x17ff8000,0x18000000)` | 32 KiB U-Boot 保留区，DT `no-map`。 |
| `[0x67000000,0x7f000000)` | Linux 7.3.6 RAM 基线实测的 384 MiB CMA，Linux 下由 `cma=384M` 动态挑选。 |
| `[0x7f67f000,0x7f6c1000)` | 264 KiB U-Boot 高端保留区。 |
| `[0x7f6c1000,0x7feaa000)` | 8,100 KiB 固件扫描输出 framebuffer，保留给继承的 VDP DMA。 |
| `[0x7feaa000,0x80000000)` | 1,368 KiB U-Boot 高端尾部保留区。 |

扣除以上区间后，本阶段识别的候选 RAM 为 `[0x01000000,0x053e0000)`、`[0x05be0000,0x063dc000)`、`[0x063e0000,0x08000000)`、`[0x08400000,0x17ff8000)`、`[0x18000000,0x67000000)` 和 `[0x7f000000,0x7f67f000)`。首次 Shell 仅使用第一段中的 48 MiB。后续开放完整 DDR 前需核对 U-Boot LMB、视频及其他 DMA 主机的活动状态，并基于交给 OS 的 DTB 重新核对 CMA 和保留区。EDK II 枚举的内存边界由资源 HOB 和页表共同限定，DT `no-map` 记录不代表 TZASC 等硬件访问控制已验证。

| 本阶段地址 | 用途 |
| --- | --- |
| `[0x01ffffc0,0x02000000)` | U-Boot 64 字节 legacy uImage 头，TFTP 目的地址 `0x01ffffc0`。 |
| `[0x02000000,0x02400000)` | XIP FD、SEC 和压缩 DXE FV。Load、Entry 均为 `0x02000000`，UEFI 标记 FD 为 Reserved。 |
| `[0x02400000,0x04ff0000)` | HOB 从低端增长，页表、PrePi 页分配和 DXE 初始栈从高端分配。后续 DXE 池使用剩余内存。 |
| `[0x04ff0000,0x05000000)` | SEC/PrePi 初始栈 64 KiB，初始 SP=`0x05000000`。 |

`PcdSystemMemoryBase=0x02000000`，`PcdSystemMemorySize=0x03000000`。BL31 和高端固件 framebuffer 均在 EDK II 恒等映射之外。

[U-Boot bdinfo](logs/184-uboot-env-bdinfo.txt) · [2 GiB DT](src/hi3798mv320-fiberhome-hg680kd-arm64-all-2g.dts) · [7.3.6 保留内存和 CMA 实测](logs/498-qemu-kvm-ram-boot-final.txt)

## 最小硬件

| 硬件 | 地址和中断 | 第 1 阶段驱动 |
| --- | --- | --- |
| UART0 / COM4 | PL011 `0xf8b00000`，4 KiB，UART/APB 75 MHz，SPI 49 / INTID 81，电平高 | 115200 8N1，轮询收发。使用原厂引导链已打开的时钟和 pinmux。 |
| ARM Generic Timer | `CNTFRQ_EL0=24000000`，CPU 系统寄存器接口。安全物理 PPI 13 / INTID 29，非安全物理 PPI 14 / INTID 30，虚拟 PPI 11 / INTID 27，EL2 物理 PPI 10 / INTID 26，EL2 虚拟 PPI 12 / INTID 28。 | ArmArchTimerLib 和 TimerDxe。首试原厂 EL1 路径使用虚拟计数器/定时器。 |
| GICv3 | GICD `0xf1000000`/64 KiB，GICR `0xf1040000`/512 KiB，四个 redistributor 基址递增 `0x20000`。CPU 接口使用 `ICC_*` 系统寄存器，维护中断 PPI 9 / INTID 25。 | ArmGicDxe 负责本启动核和定时器 IRQ。 |
| 系统复位 / 看门狗 | PSCI `SYSTEM_RESET` SMC `0x84000009`，无独立 IRQ。原厂 DT 的 watchdog 为 `0xf8a2c000`/4 KiB、SPI 29 / INTID 61。BL31 复位例程使用 `0xf8a22178` 和该 watchdog 窗口。U-Boot warm reset 交接用 `0xf8a80030`、`0xf8a80034` 和 RMR。 | UEFI `ResetSystem` 经 PSCI 调用 BL31。UEFI `WatchdogTimerDxe` 使用 Boot Services 定时事件，硬件看门狗由 BL31 管理。 |

[最小 ARM64 DTS](src/hi3798mv320-fiberhome-hg680kd-arm64.dts) · [KVM 定时器与维护中断](src/hi3798mv320-fiberhome-hg680kd-arm64-kvm-test.dts) · [原厂 FDT 来源](VPU-REVERSE.md)（本地反编译输出为 `artifacts/vpu-reverse-factory/out/factory.dts`）

## 平台与构建

[Hg680kdPkg](edk2/Hg680kdPkg) 采用固定地址的 SEC，复用 EmbeddedPkg PrePi 库建立 PI HOB、解压 FV 和进入 DXE。这条单核 RAM 试验路径将 PEI 所需的准备工作合入 PrePi。DXE 包含 CPU、GIC、定时器、PSCI、RAM 变量、串口终端、BDS 和 ShellPkg。固件包含的软件 RTC 只依赖构建时间和通用计数器。初版不枚举 USB、eMMC、网络或 HDMI 控制器，TFTP 由原厂 U-Boot 完成。

上游固定为 [TianoCore edk2-stable202502](https://github.com/tianocore/edk2/tree/fbe0805b2091393406952e84724188f8c1941837)（`fbe0805b2091393406952e84724188f8c1941837`）。远端工作树按现有约定使用 `~/hg680kd-mainline`，预计复用其 `source/gcc-14.2.0-nolibc/aarch64-linux/bin/aarch64-linux-` 工具链前缀，EDK II 独立检出拟置于 `~/hg680kd-edk2/edk2`。原始和更新后的 DPAPI 凭据均被 `hedc@ArchLinux-E5-Server` 拒绝，远端目录与构建尚未验收。

交付镜像在本机 `X:\msys64` 构建。EDK II 检出位于 `%TEMP%\edk2-hg680kd-src`，交叉工具链前缀为 `%TEMP%\edk2-mv320-toolchain\bin\aarch64-none-elf-`（Arm GNU Toolchain 14.2.Rel1，GCC 14.2.1）。BaseTools 使用 MSYS2 GCC 15.2.0、Python 3.12.13 和 GNU Make 4.4.1。最终 DEBUG 构建成功，BaseTools 测试 303 项通过，链接器报告一次 LTO 串行编译提示。 [环境记录](logs/edk2-mv320-shell/build-environment.txt) · [构建日志](logs/edk2-mv320-shell/build.txt)

```bash
git clone --depth 1 --branch edk2-stable202502 https://github.com/tianocore/edk2.git /path/to/edk2
git -C /path/to/edk2 submodule update --init --depth 1 \
    BaseTools/Source/C/BrotliCompress/brotli \
    MdeModulePkg/Library/BrotliCustomDecompressLib/brotli \
    MdePkg/Library/BaseFdtLib/libfdt MdePkg/Library/MipiSysTLib/mipisyst
GCC5_AARCH64_PREFIX="$PWD/source/gcc-14.2.0-nolibc/aarch64-linux/bin/aarch64-linux-" \
    bash scripts/build_edk2_mv320.sh /path/to/edk2 artifacts/edk2-mv320-shell
```

## 分阶段验收

1. 原厂 BL31 路径在 COM4 独占会话下停止 autoboot，读取 ATF 到 RAM 并核对 `fa236592`，TFTP 传输后核对长度和 uImage RAM CRC32。启动后记录 SEC、PrePi、DXE 和 `Shell>`，执行 `ver`、`memmap -sfo` 和 `reset -c`。验证每条页对齐描述符、无重叠、FD 为 Reserved，检查异常诊断并拦截复位后的 autoboot。
2. 使用已验证的 BL31 RAM 版重复同一 EDK II 镜像验证，记录真实 EL2、定时器中断及 reset。只有经过实机观测的组合计入验收。
3. 后续扩大 RAM、验证可交给 Linux 的 DTB 和 DMA 生命周期，再逐项引入 SMP、介质只读枚举与原生显示。持久化启动和变量另立阶段。

试验的板上命令只涉及串口、易失 U-Boot 环境、原厂 ATF 读取、TFTP、RAM CRC 和 Shell。禁止 `saveenv`、OTP、eMMC 写入和 USB 文件写入。若从运行中的 USB Linux 启动测试，先经既有 Linux 重启交接到 U-Boot，Linux 原系统的正常同步与本次固件写入记录分别核对。

在 `fastboot#` 下可以从项目根目录重复验收。EL2 路径的脚本会先验证现有 RAM 版 BL31 的 SHA256。

```powershell
$image = 'artifacts/edk2-mv320-shell/hg680kd-edk2-shell.uImage'
python scripts/verify_edk2_mv320.py $image artifacts/edk2-mv320-shell/retest-el1.log
python scripts/verify_edk2_mv320.py $image artifacts/edk2-mv320-shell/retest-el2.log `
    --overlay "$env:TEMP\hg680kd-bl31-el2-ram.bin" --exit-shell
```

## 实机结果

2026-11-29，HG680KD 通过 COM4 115200 8N1 独占串口操作。TFTP 服务端为 Windows `192.168.6.172:1069`，U-Boot 临时地址为 `192.168.6.249`。镜像传输 4,194,368 字节，并从 `0x01ffffc0` 至 `0x023fffff` 回读 CRC32。两条路径均使用同一镜像。

| 路径 | SEC 实测 | Shell 与回程 |
| --- | --- | --- |
| 原厂 BL31，CRC32 `fa236592` | EL1，`SP_in=0`，`DAIF=0x03c0`，`SCTLR_EL1=0x30d00800`，`CNTFRQ=24000000` | Shell 2.2 / UEFI 2.70，`ver`、`memmap -sfo` 和 `reset -c` 通过，经 BootROM 返回 `fastboot#`。 |
| EL2 BL31 RAM 版，CRC32 `33869343` | EL2，`SP_in=0`，`DAIF=0x03c0`，`SCTLR_EL2=0x30c50830`，`CNTFRQ=24000000` | Shell 2.2 / UEFI 2.70，`ver`、`memmap -sfo` 和 `exit` 通过。Shell 返回 BDS 后由平台请求 PSCI 复位，经 BootROM 返回 `fastboot#`。 |

两份 `memmap -sfo` 的 37 条记录逐字节一致，覆盖 `[0x02000000,0x05000000)` 的全部 48 MiB。描述符按 4 KiB 对齐、大小与页数一致、无重叠。`[0x02000000,0x02400000)` 为 Reserved，其余描述符全部位于分配窗口内。最终两轮启动、交互和复位记录无同步异常、SError 或断言。早期调试曾因 ConSplitter、固件卷块大小、动态 PCD、HII 导出和 ShellLib 启动配置停机，最终交付镜像包含上述修复。

| 交付文件 | SHA256 | U-Boot RAM CRC32 |
| --- | --- | --- |
| `hg680kd-edk2-shell.uImage` | `fa090f892a3dfd92cc7169265fca3ee93f1a4e0429f9867f9b33a662b99dae5a` | `b7270077` |
| `HG680KD.fd` | `3b04badef2fb675f9647db19e72c31ac1163c57ea077179e3c6e69ae84f235a3` | 镜像负载，包含在上面的回读范围中 |

板端试验从 eMMC 读取原厂 ATF、由 TFTP 写入 DDR、在 RAM 修改临时 U-Boot 环境和 UEFI 变量。未下发 USB 文件或根分区写入、eMMC 擦写、OTP 操作或 `saveenv`。BootROM 正常打印原厂的 OTP 校准信息。进入试验前曾从正在运行的 USB Linux 重启，该系统此前以读写方式挂载 USB 根及 `/boot`，其正常同步属于既有 Linux 的重启过程。

验收后通过 U-Boot 从量产 U 盘 LBA 4136 只读回取 29,777 个扇区。前 15,245,384 字节的文件范围 CRC32 为 `bfbdcf62`，与已部署的 USB Linux 7.3.6 镜像一致。本机对照镜像 SHA256 为 `6fddb34f1d0c5bff8ff663251e77ec2998601c19b4166dedee7588c416fb34b1`。盒子最终停在 `fastboot#`。 [USB 只读回取](logs/edk2-mv320-shell/com4-usb-lba-readback.txt) · [USB 部署基线](USB-FINAL-ACCEPTANCE.md)

[EL1 串口日志](logs/edk2-mv320-shell/com4-el1.txt) · [EL1 memmap](logs/edk2-mv320-shell/com4-el1.memmap.csv) · [EL2 串口日志](logs/edk2-mv320-shell/com4-el2.txt) · [EL2 memmap](logs/edk2-mv320-shell/com4-el2.memmap.csv) · [镜像 SHA256 清单](logs/edk2-mv320-shell/SHA256SUMS)


本地完整日志与镜像位于 `artifacts/edk2-mv320-shell/`。版本库中的串口日志去除了终端控制码和设备 MAC，构建日志中的本机路径使用了目录简称。
