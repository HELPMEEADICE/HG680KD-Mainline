# HG680KD（Hi3798MV320）EDK II RAM Bring-up

目标是在 COM4 上从原厂 U-Boot 纯 RAM 启动 AArch64 EDK II 和内置 UEFI Shell，并用实机日志核对 BL33 交接、内存映射和复位。

带 2 GiB DDR 资源表、HDMI GOP 和 FrontPage 的当前镜像见[第 3 阶段](#第-3-阶段的全量-ddr-gop-与-frontpage)。

## 第 1 阶段的 BL33 交接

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

上游固定为 [TianoCore edk2-stable202502](https://github.com/tianocore/edk2/tree/fbe0805b2091393406952e84724188f8c1941837)（`fbe0805b2091393406952e84724188f8c1941837`）。第 1 阶段的远端 SSH 认证失败，使用下述本机构建。第 2 阶段已通过远端构建，见后文。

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

## 第 2 阶段的平台 DXE

第 2 阶段沿用两条 BL31 交接路径。固件卷仍位于 `[0x02000000,0x02400000)`，DXE RAM 窗口仍为 `[0x02000000,0x05000000)`。SEC 增加 SP805 的 4 KiB Device MMIO 映射，并为 UART、GICD、GICR 和 SP805 发布 GCD 资源。看门狗之外的安全寄存器窗口继续由原厂 BL31 管理。

| 接口 | 实现 |
| --- | --- |
| Reset Architecture / `gRT->ResetSystem()` | 保留 ResetSystemRuntimeDxe，使用板级 ResetSystemLib。冷复位经 PSCI `SYSTEM_RESET`。热复位先查询 `PSCI_FEATURES(SYSTEM_RESET2)`，支持时使用架构 warm reset，返回或不支持时冷复位。原厂 BL31 的 `SYSTEM_OFF` 分支报告 `System Off: operation not handled.` 后进入终止路径。当前关机请求以 PSCI 冷复位收尾，板级断电能力待实现。 |
| Watchdog Timer Architecture / `gBS->SetWatchdogTimer()` | 板级 WatchdogDxe 驱动 `0xf8a2c000` 的 24 MHz 海思 SP805 兼容看门狗。运行期间保持解锁，停用后上锁，因为上锁会冻结计数。UEFI 到期时通知注册者并请求 PSCI 冷复位。两阶段硬件复位比 UEFI 超时晚 1 秒，在 CPU 无法处理 IRQ 时仍能到期。喂狗重新装载硬件和软件计时器，参数 0 或 ExitBootServices 停止硬件。支持 BDS 的 300 秒启动看门狗。INTID 61 的第一阶段中断保留屏蔽，硬件复位独立于 GIC 分发。 |
| Timer Architecture / `Stall` / `SetTimer` | ARM Generic Timer 虚拟定时器 PPI 27，`CNTFRQ=24 MHz`，DXE 名义节拍 1 ms。EL2 继续由 SEC 设置 `HCR_EL2.TGE`。 |
| Real Time Clock Architecture / `GetTime` / `SetTime` | 沿用 VirtualRealTimeClockLib。上电默认基准来自固定的 `SOURCE_DATE_EPOCH=1764547200` 加通用计数器。设定值与时区来自 RAM 变量，复位后回到默认基准。板级 DTS 未枚举可用的掉电保持 RTC，唤醒闹钟留待后续平台接入。 |
| Device Path / Serial I/O / CPU I/O 2 | 沿用标准 Device Path 三个工具协议及 PL011 → SerialDxe → TerminalDxe 路径。新增 CPU I/O 2，支持测试 RAM 和四个已映射 MMIO 窗口，拒绝未映射地址、端口 I/O 和对 FD 的写入。GPIO、时钟、DMA 和存储总线在接入实际驱动后再发布对应协议。 |

[ARM PSCI 规范](https://documentation-service.arm.com/static/60feb9bf3d73a34b640e1b67) · [ARM SP805 技术手册](https://documentation-service.arm.com/static/5e8e206788295d1e18d372ff) · [海思 STB WDT 寄存器差异](https://lore-kernel.gnuweeb.org/linux-arm-kernel/20261124012755.328774-3-mmyangfl%40gmail.com/) · [UEFI ResetSystem 规范](https://uefi.org/specs/UEFI/2.10/08_Services_Runtime_Services.html#resetsystem)

### 远端构建与验收复现

在 `hedc@ArchLinux-E5-Server` 使用第 1 阶段列出的同一上游版本及四个子模块，将 EDK II 检出到 `/home/hedc/hg680kd-edk2/edk2`。Windows 项目根目录打包并上传板级源码。以下命令通过 DPAPI 凭据文件连接，服务器主机密钥由 `remote.py` 校验。

```powershell
$cred = "$env:TEMP\hg680kd-ssh-edk2-mv320.dpapi"
$bundle = "$env:TEMP\hg680kd-dxe-base-inputs.tar"
$remote = '/home/hedc/hg680kd-mainline'
$output = 'artifacts/edk2-mv320-dxe-base'
tar.exe -cf $bundle edk2/Hg680kdPkg scripts/build_edk2_mv320.sh scripts/pack_edk2_mv320.py scripts/pack_arm64.py
.\scripts\remote.ps1 -PasswordFile $cred put $bundle "$remote/inputs/hg680kd-dxe-base-inputs.tar"
.\scripts\remote.ps1 -PasswordFile $cred run '
set -e
cd /home/hedc/hg680kd-mainline
mkdir -p source/edk2-mv320-dxe-base
tar -xf inputs/hg680kd-dxe-base-inputs.tar -C source/edk2-mv320-dxe-base
export GCC5_AARCH64_PREFIX="$PWD/source/gcc-14.2.0-nolibc/aarch64-linux/bin/aarch64-linux-"
export EXTRA_OPTFLAGS="-Wno-error=unused-but-set-variable -Wno-error=discarded-qualifiers"
bash source/edk2-mv320-dxe-base/scripts/build_edk2_mv320.sh /home/hedc/hg680kd-edk2/edk2 out/edk2-mv320-dxe-base
'
New-Item -ItemType Directory -Force $output | Out-Null
foreach ($file in 'hg680kd-edk2-shell.uImage','HG680KD.fd','SHA256SUMS','build.log','build-environment.txt','BOOT.Fv.map') {
    .\scripts\remote.ps1 -PasswordFile $cred get "$remote/out/edk2-mv320-dxe-base/$file" "$output/$file"
}
Get-FileHash "$output/hg680kd-edk2-shell.uImage", "$output/HG680KD.fd"
Get-Content "$output/SHA256SUMS"
```

从 `fastboot#` 开始，每次只运行一个 COM4 验收进程。每项复位试验都重新 TFTP 启动，脚本在回到原厂 U-Boot 时停止 autoboot。两个日志路径需为新文件。

```powershell
$image = "$output/hg680kd-edk2-shell.uImage"
python scripts/verify_edk2_mv320.py $image "$output/com4-el1.txt" --dxe-base
python scripts/verify_edk2_mv320.py $image "$output/com4-el2.txt" --dxe-base `
    --overlay "$env:TEMP\hg680kd-bl31-el2-ram.bin"
```

Shell 通过 `dh`、`drivers`、`devices` 和 `memmap -sfo` 枚举平台。内置诊断命令 `dxecheck` 检查架构协议、CPU I/O 2、FD CRC32、RTC、Stall、单次和周期定时，以及看门狗装载、续期和取消。独立测试覆盖 `reset -c`、`exit`、直接调用冷复位/热复位/关机，及普通和屏蔽 IRQ 的看门狗超时。

### 第 2 阶段实机结果

2026-11-29 在 `ArchLinux-E5-Server` 使用 AArch64 GCC 14.2.0 构建 DEBUG 镜像。BaseTools 使用 GCC 16.2.1 和 Python 3.14.10，303 项测试通过。构建参数仅将 GCC 16 在上游 BaseTools 中触发的两类诊断降为警告。 [构建环境](logs/edk2-mv320-dxe-base/build-environment.txt) · [构建摘要](logs/edk2-mv320-dxe-base/build-summary.txt)

COM4 115200 8N1 独占验收。EL1h 和 EL2h 分别启动 7 次，每次 TFTP 后回读同一 4,194,368 字节镜像的 RAM CRC32。原厂 BL31 前缀 CRC32 为 `fa236592`，EL2h 的 TFTP 覆盖层 CRC32 为 `33869343`，其 SHA256 与第 1 阶段一致。两条路径均回到 `fastboot#`，最终板子停在原厂 U-Boot。

| 核验项 | EL1h | EL2h |
| --- | --- | --- |
| `dh` / `drivers` / `devices` | 枚举成功，VT-100 串口终端可用 | 枚举成功，VT-100 串口终端可用 |
| DXE 架构协议和平台句柄 | 20 项检查各有 1 个句柄，含全部 13 项 DXE Core 必需架构协议 | 同 EL1h |
| `memmap -sfo` 和 FD CRC32 | 39 条对齐且无重叠的描述符，完整覆盖 48 MiB。FD 为 Reserved，Shell CRC32 `756c1687` | 描述符逐字节相同，Shell FD CRC32 `756c1687` |
| `Stall(1000000)` | 1,000,002 µs，COM4 主机计时 1.000 s | 1,000,002 µs，COM4 主机计时 1.000 s |
| 单次定时，目标 120 ms | 119.762 ms，随后未再次触发 | 119.754 ms，随后未再次触发 |
| 周期定时，20 次 × 25 ms | 总计 499.236 ms，间隔 24.236–25.000 ms | 总计 499.234 ms，间隔 24.234–25.000 ms |
| RTC 兜底 | 固定基准上的日期为 2025-12-01，采样间递增 1.003327 s | 2025-12-01，采样间递增 1.003324 s |
| SP805 装载、喂狗、取消 | 每 100 ms 递减 2,400,027 tick，成功重装。取消后控制寄存器为 0，等待 2.2 s 未复位 | 2,400,034 tick，成功重装并取消，同样等待通过 |
| 看门狗超时 | 2.016 s 到 BootROM，记录 UEFI 回调和 PSCI 复位。屏蔽 IRQ 后独立硬件复位耗时 3.016 s | 2.031 s 到 BootROM，记录 UEFI 回调和 PSCI 复位。屏蔽 IRQ 后独立硬件复位耗时 3.016 s |
| `reset -c`、`exit`、`gRT->ResetSystem()` | Shell 冷复位、BDS 回程及 API 冷复位/热复位/关机请求均回到 `fastboot#` | 同 EL1h |

两条路径的 `PSCI_FEATURES(SYSTEM_RESET2)` 均返回 `-1`，热复位测试验证的是冷复位回退。尽管 `PSCI_FEATURES(SYSTEM_OFF)` 返回 0，原厂 BL31 的断电分支仍需板级实现，关机测试验证的是可回到 U-Boot 的冷复位回退。Shell 定时事件存在 1 ms 节拍量化，表中周期总量为本轮 0.5 秒试验结果。

| 交付文件 | SHA256 | CRC32 |
| --- | --- | --- |
| `hg680kd-edk2-shell.uImage` | `09eb8460c5f4f45ba2dc358554d17766b1ff8693a1086e69a2823fc02049f365` | `9bc5c5f3`，U-Boot 从 `0x01ffffc0` 回读 |
| `HG680KD.fd` | `3cab583c5077722e5f859242e32dd77d5f58a05359caf1296765c3deb006f9a4` | `756c1687`，Shell 从 `0x02000000` 回读 4 MiB |

完整构建及验收记录在 `artifacts/edk2-mv320-dxe-base/`。最终 14 次回程无同步异常、SError、断言或卡死。操作限于 U-Boot 临时环境、原厂 ATF 只读回取、TFTP 和 RAM 内的 Shell。未写入 U 盘的 `/boot/boot.img` 或根分区，未刷写 eMMC，未下发 OTP 操作，未执行 `saveenv`。BootROM 的正常 OTP 校准输出仍可见。

[EL1h 串口摘录](logs/edk2-mv320-dxe-base/com4-el1.txt) · [EL2h 串口摘录](logs/edk2-mv320-dxe-base/com4-el2.txt) · [EL1h memmap](logs/edk2-mv320-dxe-base/com4-el1.memmap.csv) · [EL2h memmap](logs/edk2-mv320-dxe-base/com4-el2.memmap.csv) · [SHA256 清单](logs/edk2-mv320-dxe-base/SHA256SUMS)

## 第 3 阶段的全量 DDR、GOP 与 FrontPage

使用第 2 阶段通过 14 轮双路径验收的 `09eb8460…` 镜像所对应的平台源代码。当前 `bdinfo` 报告单个 `[0x00000000,0x80000000)` DDR bank，`getinfo ddrfree` 从 `0x01000000` 开始。原厂 `lmb` 和 `fdt` 命令不可用，分配边界按原厂 DTB、原厂启动期间打印的 DDR 分配块、现有 2 GiB DT 和 ARM64 RAM 测试记录交叉核对。引导前回读 G0 活动地址为 `0x7f6c1000`，V0 未启用。原厂 DTB 的 memreserve `[0x053e0000,0x05be0000)` 包含各固件日志，另有 `[0x063dc000,0x063e0000)` kdump。Linux 的 `[0x67000000,0x7f000000)` 来自 `cma=384M` 的动态分配，UEFI 可使用这段 DDR。 [U-Boot 实读](logs/edk2-mv320-gop-uiapp/uboot-preflight.txt) · [原厂 DTB 摘要](logs/04-factory-dtb-summary.txt) · [ARM64 2 GiB RAM 测试](logs/218-mainline-arm64-all-2g-full.txt)

| DDR 半开区间 | HOB 与用途 |
| --- | --- |
| `[0x00000000,0x01000000)` | Reserved，BL31 交接参数及 U-Boot 运行区域。 |
| `[0x01000000,0x02000000)` | System Memory，TFTP legacy uImage 头已由 U-Boot 消费。 |
| `[0x02000000,0x02400000)` | Reserved，4 MiB XIP FD，另发布 FV HOB。 |
| `[0x02400000,0x053e0000)` | System Memory，包含原有 HOB、PrePi 页分配和 SEC 初始栈。 |
| `[0x053e0000,0x05be0000)` | Reserved，固件日志。 |
| `[0x05be0000,0x063dc000)` | System Memory。 |
| `[0x063dc000,0x063e0000)` | Reserved，崩溃日志。 |
| `[0x063e0000,0x07000000)` | System Memory。 |
| `[0x07000000,0x07800000)` | Reserved，独立 GOP 帧缓冲。可见字节为 `[0x07000000,0x077e9000)`。 |
| `[0x07800000,0x08000000)` | System Memory。 |
| `[0x08000000,0x08400000)` | Reserved，ATF，BL31 入口 `0x08020000`。 |
| `[0x08400000,0x17ff8000)` | System Memory。 |
| `[0x17ff8000,0x18000000)` | Reserved，原厂低端保留区。 |
| `[0x18000000,0x7f67f000)` | System Memory，包含 Linux 动态 CMA 的原地址。 |
| `[0x7f67f000,0x80000000)` | Reserved，原厂高端保留区，含 `[0x7f6c1000,0x7feaa000)` 旧帧缓冲。 |

2,147,483,648 字节 DDR 中，2,095,525,888 字节（1,998.449 MiB）以 `EFI_RESOURCE_SYSTEM_MEMORY` 发布，51,957,760 字节（49.551 MiB）由 GCD 作为 `EfiReservedMemoryType` 发布。系统内存以 WB 恒等映射，GOP 保留区映射成 Normal Non-cacheable，FD 继续以 WB 恒等映射供 XIP 使用。其余保留区不进入非安全世界页表。显示 Device MMIO 新增 CRG `[0xf8a22000,0xf8a23000)`、VDP `[0xf8cc0000,0xf8cd0000)`、TX `[0xf8ce0000,0xf8ce2000)` 和 PHY `[0xf8d30000,0xf8d31000)`。这些范围作为 GCD MMIO 资源发布。SEC 的 PHIT 早期分配仍在 `[0x02400000,0x05000000)`，DXE 接手后接纳其它 DDR 段。 [DDR 范围](edk2/Hg680kdPkg/Include/PlatformMemory.h) · [SEC HOB 与页表](edk2/Hg680kdPkg/Sec/Sec.c)

### GOP 与控制台

1. AVMUTE 并关闭音频包、AVI、DRM 包和 PHY 通道，在消隐区停止 DHD0 并等更新锁存。隔离 PHY，回读 `0xf8d30098[20]` 掉锁。关闭 TX 像素门控，将 HPLL 置掉电并检查 `0xf8a22150[3]` 清零。
2. HPLL `CRG+0x28/+0x2c` 写入 `0x11800000/0x00001031`，等 HPLL 锁定，重开 VDP/TX 像素路径并释放 PHY 复位。PHY 应用已实测的 MV320 EC 148.5 MHz 驱动行，`+0x50/+0x54` 使用 1/10 TMDS 图样，`+0x68=0x0075d75d`，等待 `PHY+0x98[20]`。
3. DHD0 写入 1920×1080 活动区、2200×1125 总计，水平肩与同步为 `88/44/148`，垂直为 `4/5/36`。GP0 采用 1:1，HD0 mixer 只接 GP0，关闭旧 V0/VP0。G0 设置 FDR 格式 `0x68`、不使用像素 alpha、物理地址 `0x07000000` 和 7,680 字节步长，分别提交 G0、GP0、DHD0 更新。校验 G0 活动地址 `VDP+0x8b38`。
4. TX Video `+0x134/+0x180/+0x18c/+0x1a8` 配置 `0x440/0x08/0/0x11`，RGB 8 bpc、CSC 旁路。TX Packet `+0x18/+0x1c/+0x20` 为 `0x000d0282/0x04a002b9/0x00000010`，发布 VIC 16、RGB limited、16:9 和 underscan。启用 24 bit GCP 和 EOTF 0 SDR InfoFrame，关闭 TX 加扰。打开 PHY 输出并等 TX 测频完成，核对稳定状态、活动区、总计、像素和 TMDS 时钟，再解除 AVMUTE。PLL、时序和地址锁存均有超时，失败时 BDS 仍可通过 COM4 操作。 [GOP 寄存器序列](edk2/Hg680kdPkg/GraphicsOutputDxe/Display.c) · [已验收的 HDMI/DRM 基线](HDMI-DRM-ACCEPTANCE.md)

GOP 模式 0 为 `PixelBlueGreenRedReserved8BitPerColor`，`PixelsPerScanLine=1920`，`FrameBufferSize=8294400`。`SetMode(0)` 清屏，写入型 Blt 清理目标行的 D-Cache。帧缓冲使用 Normal Non-cacheable，以便通过 `FrameBufferBase` 直接写像素的调用者也可以被 VDP 看见。`dxecheck gop` 通过实际 GOP 句柄对四种 Blt 和带偏移的 Delta 做回读，包含贴近屏幕底边的向下重叠复制。

`UiApp` 是 BDS 默认界面。`GraphicsConsoleDxe` 和 COM4 `TerminalDxe` 使用共同支持的 100 列 × 31 行，`ConSplitterDxe` 镜像输出，COM4 保留 VT100 输入。方向键选择 `Boot Manager` 后按 Enter，进入子菜单再按 Enter 启动内置 `UEFI Shell`，Esc 可从子菜单返回。FrontPage 的 `Continue` 也可进入 Shell。Shell 中 `reset -c` 返回 `fastboot#`。

### 第 3 阶段复现

在 Windows 项目根目录运行以下命令。远端使用第 2 阶段的 EDK II 检出、四个子模块和交叉工具链。`build_edk2_mv320.sh` 在临时目录合入板级 Setup Browser 配色，原 EDK II 检出无需手工修改。

```powershell
$cred = "$env:TEMP\hg680kd-ssh-edk2-mv320.dpapi"
$bundle = "$env:TEMP\hg680kd-gop-uiapp-inputs.tar"
$remote = '/home/hedc/hg680kd-mainline'
$output = 'artifacts/edk2-mv320-gop-uiapp'
tar.exe -cf $bundle edk2/Hg680kdPkg scripts/build_edk2_mv320.sh scripts/pack_edk2_mv320.py scripts/pack_arm64.py
.\scripts\remote.ps1 -PasswordFile $cred put $bundle "$remote/inputs/hg680kd-gop-uiapp-inputs.tar"
.\scripts\remote.ps1 -PasswordFile $cred run '
set -e
cd /home/hedc/hg680kd-mainline
mkdir -p source/edk2-mv320-gop-uiapp
tar -xf inputs/hg680kd-gop-uiapp-inputs.tar -C source/edk2-mv320-gop-uiapp
export GCC5_AARCH64_PREFIX="$PWD/source/gcc-14.2.0-nolibc/aarch64-linux/bin/aarch64-linux-"
export EXTRA_OPTFLAGS="-Wno-error=unused-but-set-variable -Wno-error=discarded-qualifiers"
bash source/edk2-mv320-gop-uiapp/scripts/build_edk2_mv320.sh /home/hedc/hg680kd-edk2/edk2 out/edk2-mv320-gop-uiapp
'
New-Item -ItemType Directory -Force $output | Out-Null
foreach ($file in 'hg680kd-edk2-shell.uImage','HG680KD.fd','SHA256SUMS','build.log','build-environment.txt','BOOT.Fv.map') {
    .\scripts\remote.ps1 -PasswordFile $cred get "$remote/out/edk2-mv320-gop-uiapp/$file" "$output/$file"
}
Get-FileHash "$output/hg680kd-edk2-shell.uImage", "$output/HG680KD.fd"
Get-Content "$output/SHA256SUMS"
```

保留 `fastboot#`，连接 MS2131 的 HID 和 UVC 接口，并释放 COM4 与 `USB2 Video` 采集设备。脚本依赖 `pyserial`、Pillow 和 Windows FFmpeg/DirectShow。每个日志文件名需为新文件。EL2 路径复用第 2 阶段的 256 KiB BL31 RAM 覆盖层，脚本先校验它的 SHA256。两次测试均在同一 COM4 独占连接中发起 TFTP、核对 RAM CRC32、操控 FrontPage、采集画面、执行 Shell 验证，并拦截复位后的自动引导。

```powershell
$image = "$output/hg680kd-edk2-shell.uImage"
python scripts/verify_edk2_gop.py $image "$output/com4-el1.log"
python scripts/verify_edk2_gop.py $image "$output/com4-el2.log" --overlay "$env:TEMP\hg680kd-bl31-el2-ram.bin"
```

### 第 3 阶段实机结果 · 2026-11-29

ArchLinux-E5-Server 使用固定 EDK II 版本 `fbe0805b2091393406952e84724188f8c1941837` 完成 AArch64 DEBUG 构建。BaseTools 303 项测试通过，链接器报告一次 LTO 串行编译提示。EL1h 和 EL2h 经同一镜像分别完整验收一次。 [构建环境](logs/edk2-mv320-gop-uiapp/build-environment.txt) · [构建摘要](logs/edk2-mv320-gop-uiapp/build-summary.txt)

| 核验项 | EL1h | EL2h |
| --- | --- | --- |
| BL31 与 SEC | 原厂前缀 CRC32 `fa236592`，SEC 确认 EL1 | 纯 RAM 覆盖层 CRC32 `33869343`，SEC 确认 EL2 |
| HDMI TX 与 MS2131 | 148.500 MHz 像素与 TMDS 时钟，RX 1920×1080 / 2200×1125，VIC 16，RGB，GCP CD=4，SDR EOTF=0 | 同 EL1h |
| 显示锁定与扫描 | HPLL `0x0000007f`，PHY `0x00102003`，G0 `0x07000000`，fetch/VDP underflow 为 0 | PHY `0x00102007`，其余相同 |
| 图形与串口交互 | 方向键移动高亮，Enter 进 Boot Manager，Esc 回 FrontPage，再经 Boot Manager 进入 Shell | 同 EL1h |
| `memmap -sfo` | 61 条描述符完整覆盖 2 GiB DDR，8 个 Reserved 区间，互不重叠；Shell 启动后 `Available` 为 2,077,851,648 字节 | CSV 逐字节一致 |
| `dh -p GraphicsOutput` 和 `dxecheck gop` | 2 个 GOP 句柄，硬件模式 0 和四种 Blt 回读通过 | 同 EL1h |
| `dxecheck` | 20 项平台协议检查通过，包括 13 项必需 DXE 架构协议；24 MHz Generic Timer、RTC 递增、SP805 装载/喂狗/取消通过 | 同 EL1h |
| `reset -c` | 经 BootROM 返回 `fastboot#` | 经 BootROM 返回 `fastboot#`，最终停在提示符 |

60.000 Hz 由 TX 实测 148.500 MHz 除以 RX 的 2200×1125 总计得到。GOP 镜像不发音频，MS2131 的 ACR N/CTS 为 0。DirectShow 以 1920×1080 MJPEG、30 fps 取样，每条路径在首页、移动高亮后和 Boot Manager 各核验 15 帧。90 帧稳态样本均显示蓝底白字，未见黑屏、偏色、花屏或撕裂。两条路径的三张对应截图逐字节一致。 [FrontPage](logs/edk2-mv320-gop-uiapp/com4-el1.frontpage.png) · [移动高亮](logs/edk2-mv320-gop-uiapp/com4-el1.highlight.png) · [Boot Manager](logs/edk2-mv320-gop-uiapp/com4-el1.boot-manager.png) · [EL1h 接收与采集数据](logs/edk2-mv320-gop-uiapp/com4-el1.json) · [EL2h 接收与采集数据](logs/edk2-mv320-gop-uiapp/com4-el2.json)

| 交付文件 | SHA256 | CRC32 |
| --- | --- | --- |
| `hg680kd-edk2-shell.uImage`（4,194,368 字节） | `358191c4f40e7d8f51370beafde56631edace78c79ddd8e748cfd8afc2f8ee3a` | `e1670103`，两次均由 U-Boot 从 `0x01ffffc0` 回读 |
| `HG680KD.fd`（4,194,304 字节） | `d73fa102016bb17d8863add6babb0c0c7abe360341cc4d7bfc72c9fdfb3833d5` | `ef9d0903`，两次均由 Shell 从 `0x02000000` 回读 |

最终两轮未出现同步异常、SError、断言或卡死。板端操作限于易失 `setenv`、原厂 ATF 只读加载、TFTP、RAM CRC32 和 RAM 内引导及交互。U 盘 `/boot/boot.img` 与根分区及 eMMC 均零写入，未下发 OTP 操作，未执行 `saveenv`。 [EL1h COM4 摘录](logs/edk2-mv320-gop-uiapp/com4-el1.txt) · [EL2h COM4 摘录](logs/edk2-mv320-gop-uiapp/com4-el2.txt) · [EL1h memmap](logs/edk2-mv320-gop-uiapp/com4-el1.memmap.csv) · [EL2h memmap](logs/edk2-mv320-gop-uiapp/com4-el2.memmap.csv) · [SHA256 清单](logs/edk2-mv320-gop-uiapp/SHA256SUMS)
