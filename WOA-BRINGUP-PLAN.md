# HG680KD Windows on ARM 固件适配与部署实施方案

目标是在 HG680KD 上经 RAM BL31 → EDK II → `bootmgfw.efi` → `winload.efi` → `ntoskrnl.exe`，先让 ARM64 WinPE 进入内核，再从独立 USB 测试盘启动完整 Windows，最终验收 1080p60 桌面和双 xHCI。本文记录的是方案和验收门槛。当前实机证据覆盖 UEFI Shell 与 Linux DT 路径，Windows ACPI、Runtime 虚拟地址切换及 Windows 驱动接管均待测。

本轮只新增本文。后续板端沿用 TFTP 纯 RAM 装载和临时引导参数，原 Linux U 盘的 `/boot`、根分区及交换分区全程保护，禁止刷写 eMMC、操作 OTP 和执行 `saveenv`。Windows 试验前拔下原 Linux U 盘，固件和 ACPI 均不发布板载 eMMC、MTD、NVMEM 或 OTP 设备。后文所有 Windows 介质写入命令面向独立测试盘或主机上的镜像副本。

## 1. 启动前置条件与底座差距

### 1.1 基线、异常级别和内存

已对 `artifacts/edk2-mv320-usb/hg680kd-edk2-shell.uImage` 计算 SHA256，结果为 `17b07df68415bcab0c932d9934cd8ce5e337b4628cb20f8ddbb33f80681ef540`，长度为 4,194,368 字节。对照 U-Boot RAM CRC32 `a3b15778`。EL2h RAM BL31 的 256 KiB 覆盖层 SHA256 为 `5dd85cb1c7420d145d029546de9ba1fbca5fa40060eb2e8de7633feb58fe940e`，CRC32 `33869343`。固定基线及上游 `edk2-stable202502`（`fbe0805b2091393406952e84724188f8c1941837`），WoA 产物单独命名和记录散列。 [基线验收](EDK2-BRINGUP-PLAN.md#第-4-阶段的双-xhciusb-键盘与只读-fat) · [EL2 串口](logs/edk2-mv320-usb/com4-el2.txt) · [EL2 内存表](logs/edk2-mv320-usb/com4-el2.memmap.csv)

| 项目 | 已有证据 | WoA 实施和验收 |
| --- | --- | --- |
| EL2h、PSCI、SMP | 原厂 BL31 进入 EL1h，RAM BL31 通过 `SPSR_EL3=0x3c9` 进入非安全 EL2h。EDK II 启动核实测 EL2、`CNTFRQ_EL0=24000000`。Linux 已用 PSCI 1.1 SMC 拉起四核。 | UEFI Boot Services 保持最高可用非安全 EL 和恒等映射。由 OS loader 完成退出后的异常级别切换。记录交接前的 `CurrentEL`、`HCR_EL2`（特别是 SEC 设置的 `TGE`）、`CNTHCTL_EL2`、`CNTVOFF_EL2`、`ICC_SRE_EL2/EL1`。在 ACPI Linux 和 Windows 调试中核对 EL1 计数器、GIC 系统寄存器和 SMC 可达性。若 EL1 首次访问 trap，逐项归因并修改对应的固件交接状态，避免在仍使用 DXE 定时器的 EBS 回调里全量清寄存器。原厂 BL31 EL1h 可作对照，日志分别归档。 |
| 物理 DDR 与 EBS | DDR 总量 `0x80000000`（2 GiB）。HOB 发布系统 RAM 2,095,525,888 字节（1,998.449 MiB，511,603 页）。Shell `Available` 为 2,070,953,984 字节（505,604 页）。 | 保留总量及边界，使用最终 `GetMemoryMap()` 的实际描述符长度遍历，拿对应 `MapKey` 调用 EBS。若返回 `EFI_INVALID_PARAMETER`，重取 map/key 并重试。记录最后一张 map 和成功状态。系统 RAM 预算包含 Loader、Boot Services、Runtime、ACPI 等分配，EBS 后按各类型和 loader 生命周期计入可用内存。验收按地址与页数对账，Windows 显示的可用 RAM 会低于 HOB 预算。 |
| GOP 与 BasicDisplay | 1920×1080、60 Hz、`PixelBlueGreenRedReserved8BitPerColor`，1920 像素/行、7680 字节/行。GOP `FrameBufferBase=0x07000000`，`FrameBufferSize=8294400 (0x7e9000)`。 | `[0x07000000,0x077e9000)` 是有效线性像素区，整个 `[0x07000000,0x07800000)` 在最终内存表保持 `EfiReservedMemoryType`。维持 Normal Non-cacheable 或经验证兼容的 OS 映射，避免 WB 别名。启动应用接手后停止固件绘制，HDMI 时钟、PHY、VDP/G0 继续扫描。EBS 后以读 map、看 G0 活动地址及外部采集加颜色图验证，Windows 最终确认 `BasicDisplay.sys` 及桌面实际刷新。 |
| UEFI 协议及安全能力 | 已有 GOP、控制台、USB Block I/O/Disk I/O/FAT 和 RuntimeDxe。当前平台配置没有 SMBIOS 发布模块，使用 RAM 变量及 `AuthVariableLibNull`。 | Round 1 补 ACPI 和 SMBIOS。加入 `SmbiosDxe` 及板级记录发布器，至少填实机可核对的 BIOS、系统、主板、处理器及 DDR 信息，导出验证 SMBIOS ≥2.4 与 Windows 可见性。分别检查 PE/COFF AA64、EFI 设备路径、选定模式的 GOP/EDID 协议和系统表 CRC。正式 Windows 平台还需独立完成认证持久变量、Secure Boot、目标版本要求的 TPM 和真正关机等能力。 |

8 个 Reserved 半开区间依次为 `[0x00000000,0x01000000)`、`[0x02000000,0x02400000)`、`[0x053e0000,0x05be0000)`、`[0x063dc000,0x063e0000)`、`[0x07000000,0x07800000)`、`[0x08000000,0x08400000)`、`[0x17ff8000,0x18000000)`、`[0x7f67f000,0x80000000)`，合计 51,957,760 字节。旧 VDP 帧缓冲位于最后一个窗口内。ACPI 表由 DXE 另占 `EfiACPIReclaimMemory`，需要跨休眠保存的结构才用 `EfiACPIMemoryNVS`。GOP 帧缓冲保持独立 Reserved，由 GOP 把物理基址和尺寸交给 loader。用支持 1080p60 的显示器做本基线验收，后续 EDID 模式选择按 Windows GOP 要求补齐。 [板级内存定义](edk2/Hg680kdPkg/Include/PlatformMemory.h) · [GOP 实现](edk2/Hg680kdPkg/GraphicsOutputDxe/GraphicsOutput.c) · [Microsoft SoC UEFI 要求](https://learn.microsoft.com/en-us/windows-hardware/drivers/bringup/uefi-requirements-that-apply-to-all-windows-platforms) · [BasicDisplay](https://learn.microsoft.com/en-us/windows-hardware/drivers/display/microsoft-basic-display-driver) · [UEFI AArch64 绑定](https://uefi.org/specs/UEFI/2.11/02_Overview.html)

Round 1 同时导出 `LoadedImage`、Device Path、Simple Text Input、GOP、EDID、Disk/Block I/O、FAT 和串口协议的实际句柄，并复测原版 `dxecheck` 的 `Stall()` 与定时器。按 Microsoft SoC 要求，在 EBS 时将硬件交给 OS 处置，已启用的定时器和外设中断应停止或屏蔽，核心系统资源维持供电和时钟，保留 PL011 调试路径。当前 DSC/FDF 也未发布可验证的 `EFI_RNG_PROTOCOL`、UEFI Hash Service 或 TCG2 测量链。正式固件验收需满足目标版本的熵、认证变量和 PK/KEK/db/dbx、测量启动、HSTI 等要求。若固定目标 loader 在预启动阶段要求 RNG，接入经验证的熵源再继续定位。24 MHz 计数器供计时使用。 [Microsoft SoC UEFI 要求](https://learn.microsoft.com/en-us/windows-hardware/drivers/bringup/uefi-requirements-that-apply-to-all-windows-platforms)

### 1.2 Runtime Services 检查与实现门槛

| API 或依赖 | 底座与具体工作 |
| --- | --- |
| `GetTime` / `SetTime` | `RealTimeClockRuntimeDxe` + `VirtualRealTimeClockLib` 通过虚拟 Generic Timer 计数器及 RAM 变量提供逻辑 RTC。上电基准为 `SOURCE_DATE_EPOCH=1764547200`（2025-12-01 UTC），复位后回到该基准。微软的 SoC UEFI 指南把启动时读写 RTC 放在 EBS 前。仍需测试接口在 VA 切换后安全可调用，特别是首次读缺省变量及 EL1 的 `CNTVCT_EL0` 访问。若计数基准跨 EL 改变，修正连续性和偏移计算。实验启动前通过 EFI 接口设为当前 UTC，便于判读日志和签名时间错误。 |
| `GetVariable` / `SetVariable` / `GetNextVariableName` / `QueryVariableInfo` | 底座为 `VariableRuntimeDxe`，`PcdEmuVariableNvModeEnable=TRUE`。`NV|BS|RT` 可用于同一次启动实验，内容断电或复位丢失。验收使用私有 GUID，覆盖创建、覆盖、枚举、按大小查询、删除、容量耗尽及非法属性，确认 EBS 后拒绝仅有 `BS` 属性的变量写入。真实非易失后端须另行设计持久性、认证和原子更新，先用固定 EFI 文件路径启动以消除对 `Boot####` 跨重启持久化的依赖。 |
| `SetVirtualAddressMap` / `ConvertPointer` | 使用最终 map 的 `DescriptorSize`、`DescriptorVersion` 与每个 `EFI_MEMORY_RUNTIME` 记录，所有地址按 UEFI 规则映射。核对 AArch64 64 KiB 物理块内缓存属性一致、Runtime Code/Data 与 Memory Attributes Table 的权限匹配且页界不冲突。检查 EDK II RuntimeDxe 负责的镜像重定位，以及各驱动的 `gEfiEventVirtualAddressChangeGuid` 回调转换的内部指针，包括变量存储、跨模块调用目标、运行时缓存及实际需要的 MMIO 地址。使用 Boot Services 内存和指针的退出路径必须在 EBS 前封存。运行时串口若确实有访问需求，先验证 Runtime MMIO 描述符和转换路径，初版可使用 Runtime RAM 环形日志。 |
| `ResetSystem` / SP805 | 冷复位经 PSCI SMC。热复位先查询 `SYSTEM_RESET2`，失败后走冷复位。板级 `ResetShutdown()` 当前回落为冷复位，原厂 BL31 的 `SYSTEM_OFF` 无真实断电实现。SP805 `0xf8a2c000`、24 MHz，在 EBS 停止，验证 `WDTCONTROL` 及是否存在固定时长复位。FADT 采用 PSCI 复位路径。正式关机、唤醒闹钟和低功耗需板级实测后发布。 |

源码已具备初步的 VA 支持。RTC 调用 `UefiRuntimeLib` 的变量包装器，该库在 VirtualAddressChange 回调转换内部 `mInternalRT`。`VariableRuntimeDxe` 的上游回调转换 volatile/NV/临时 HOB 存储、变量全局结构及 NV cache 指针。板级 DSC 已为 Runtime Driver 选择 Null DebugLib 和 64 KiB 链接页设置。需要验证最终描述符、实际动态分配类型、回调顺序及失败码。RTC 首次取时可能惰性写入初始变量，应分别测试缺省变量与已初始化变量两条路径。 [上游 UefiRuntimeLib](https://github.com/tianocore/edk2/blob/fbe0805b2091393406952e84724188f8c1941837/MdePkg/Library/UefiRuntimeLib/RuntimeLib.c) · [上游 VariableRuntimeDxe](https://github.com/tianocore/edk2/blob/fbe0805b2091393406952e84724188f8c1941837/MdeModulePkg/Universal/Variable/RuntimeDxe/VariableDxe.c)

在 RAM 内编写独立 EBS/Runtime 探针。提前分配代码、堆栈、日志和页表并保存厂商表及 Runtime 指针。按顺序采样 EBS 前、EBS 后的物理映射及一次非恒等 VA 切换后的调用结果。探针在正确 EL、页表和异常向量下运行，切换期间保留规范要求的过渡映射，随后用无 Runtime 物理别名的映射复测。记录每个 `EFI_STATUS`、调用地址、EL、`ESR_ELx`、`ELR_ELx`、`FAR_ELx`，并做 `ResetSystem(EfiResetCold)` 独立复位用例。Linux 的 `efi`/`efivars` 结果用于交叉验证，专用探针覆盖 Linux 可能未主动调用的 `SetTime` 和 `QueryVariableInfo`。 [UEFI Runtime Services](https://uefi.org/specs/UEFI/2.10/08_Services_Runtime_Services.html) · [EDK II 平台配置](edk2/Hg680kdPkg/Hg680kd.dsc) · [板级复位](edk2/Hg680kdPkg/Library/PlatformReset.c) · [SP805 实现](edk2/Hg680kdPkg/WatchdogDxe/Watchdog.c)

### 1.3 现有介质与 Windows 版本

现有盘是 512 字节逻辑扇区的 GPT。`FS0:` 的 `HD(1,GPT,CAF68121-6E1D-421D-9F34-15CB4511505A)` 指向 `HG680KD_BOOT`，LBA `2048–1050623`，512 MiB FAT32，GPT Type GUID 为 Microsoft Basic Data（`EBD0A0A2-B9E5-4433-87C0-68B6B72699C7`）。盘上另有 1 GiB swap 和 F2FS 根（`/dev/sda3`），没有 NTFS Windows 卷。分区名、文件系统类型、GPT Type GUID 与 Shell `FSn:` 分别核对。既有启动文件位于 LBA 4136 起的固定扇区范围，保留该盘的部署并选用独立 GPT 测试盘。 [建盘日志](logs/381-armbian-img-build.txt) · [U-Boot GPT GUID 与 LBA](logs/387-uboot-usb-probe.txt) · [EDK II 设备路径](logs/edk2-mv320-usb/com4-el2.txt) · [Linux 介质验收](USB-FINAL-ACCEPTANCE.md)

固件读取 FAT ESP 上的 AA64 `bootmgfw.efi`。Windows boot library 通过 EFI Block I/O 和设备路径定位 GPT 上的 NTFS，并加载 `winload.efi`、内核和 Boot Start 驱动。Shell 只枚举 FAT 文件系统是预期现象，NTFS 分区仍应可见为 `BLKx:`。内核在 EBS 后要靠 Windows 自己的 xHCI、HUB、USB 存储和磁盘栈重新找到同一个卷。已验收的固件强制 USB Block I/O 只读，保留该策略验证纯读取的引导。若 Windows 目标 build 明确因 ESP 写入失败停止，记录操作和错误，另制仅供独立测试盘使用的固件配置。 [UEFI 本地启动存储要求](https://learn.microsoft.com/en-us/windows-hardware/drivers/bringup/uefi-requirements-that-apply-to-all-windows-platforms) · [只读补丁](edk2/Hg680kdPkg/UsbMassStorageReadOnly.patch)

首个完整系统候选可选合法取得的 Windows 10 22H2 ARM64（19045.x），并用同代或已知可运行的 ARM64 WinPE 隔离内核启动问题。之后测试一份固定 build 的 Windows 11 ARM64。现有核心实测为 Cortex-A55、具有 `atomics` 特性，逐 build 仍须确认指令、页粒度、HAL 和驱动依赖。常规 Windows 11 的 4 GB RAM、TPM 2.0、Secure Boot 能力和支持 SoC 等门槛超出现有底座。实验部署以日志和实际里程碑判定，各版本结果单独记录。 [CPU 与指令实测](ARM64-HANDOFF.md) · [Windows 11 要求](https://learn.microsoft.com/en-us/windows/whats-new/windows-11-requirements) · [Windows 支持的处理器](https://learn.microsoft.com/en-us/windows-hardware/design/minimum/windows-processor-requirements)

## 2. 静态 ACPI 表和 AML

### 2.1 集成与根表

在 `edk2/Hg680kdPkg/AcpiTables/` 使用下列 `TableHeader.h`、5 个 `.aslc` 和 `Dsdt.asl`。静态表的整数均按小端编码。ASLC 每个翻译单元只输出一张表，保留 `ReferenceAcpiTable()` 给 BaseTools 提取。表头 OEM ID `HG680K`（6 字节）、OEM Table ID `HG680KD `（8 字节），OEM Revision `1`，Creator ID `HGKD`。DSDT 由 `iasl` 生成 Creator 字段；FADT、MADT、GTDT 使用固定上游中的 ACPI 6.5 类型。表资源的本地证据见下文。 [ACPI System Description Tables](https://learn.microsoft.com/en-us/windows-hardware/drivers/bringup/acpi-system-description-tables) · [ACPI 6.6 §5.2](https://uefi.org/specs/ACPI/6.6/05_ACPI_Software_Programming_Model.html)

`AcpiTables.inf`：

```ini
[Defines]
  INF_VERSION = 1.29
  BASE_NAME = Hg680kdAcpiTables
  FILE_GUID = 7E374E25-8E01-4FEE-87F2-390C23C606CD
  MODULE_TYPE = USER_DEFINED
  VERSION_STRING = 1.0

[Sources]
  Facp.aslc
  Madt.aslc
  Gtdt.aslc
  Spcr.aslc
  Dbg2.aslc
  Dsdt.asl
  TableHeader.h

[Packages]
  MdePkg/MdePkg.dec
```

将前两项 INF 加入 `Hg680kd.dsc` 的 `[Components]` 和 `Hg680kd.fdf` 的 `[FV.DXE]`。平台表 INF 在 DSC 用普通条目，FDF 用 `RuleOverride`。使用通用 `AcpiPlatformDxe` 从 FV 读 RAW sections，交由 `AcpiTableDxe` 安装。下面的 FREEFORM GUID 与上游 `PcdAcpiTableStorageFile` 默认值一致。沿用 AArch64 ACPI 2+ 根表发布，`PcdAcpiExposedTableVersions=0x20`，再从 Shell 核对实际结果。通用发布器若中途安装失败可能留下先前已发布的表，Round 1 应在 BDS 进入验表 EFI 应用前核对完整签名列表并停机报告。后续正式入口可用事务式板级发布器在失败时按已安装的 TableKey 逆序回滚。

```ini
INF MdeModulePkg/Universal/Acpi/AcpiTableDxe/AcpiTableDxe.inf
INF MdeModulePkg/Universal/Acpi/AcpiPlatformDxe/AcpiPlatformDxe.inf
INF RuleOverride=ACPITABLE Hg680kdPkg/AcpiTables/AcpiTables.inf

[Rule.Common.USER_DEFINED.ACPITABLE]
  FILE FREEFORM = $(NAMED_GUID) {
    RAW ACPI |.acpi
    RAW ASL  |.aml
  }
```

| 表或指针 | 交付值及校验 |
| --- | --- |
| RSDP | `RSD PTR `，Revision `2`，Length `36`，由 `AcpiTableDxe` 经 `EFI_ACPI_20_TABLE_GUID` 安装进 EFI Configuration Table。验证前 20 字节和完整 36 字节 checksum 都为零，`XsdtAddress` 是有效物理地址。AArch64 配置不启用 ACPI 1.0 根，`RsdtAddress=0`。 |
| XSDT | Revision `1`，64 位物理指针，按本模块内容指向 `FACP`、`APIC`、`GTDT`、`SPCR`、`DBG2`。`FACP` 由安装器放在首项，`DSDT` 通过 `FACP.XDsdt` 访问。纯五表时 `Length=76`。微软较早的表文档有 RSDT 表述，Arm64 实测按 UEFI RSDP → XSDT 检查。 |
| FADT / `FACP` | Revision `6`，Minor `5`，Length `276`，`Flags=0x00100070`（`HW_REDUCED_ACPI`、`PWR_BUTTON`、`SLP_BUTTON`、`FIX_RTC`）。两个按钮位设为控制方法模式，DSDT 仅在有板级设备时才发布按钮，`FIX_RTC` 标明无固定寄存器 RTC 唤醒状态。`ARM_BOOT_ARCH=0x0001`（PSCI compliant，HVC 位清零，使用 SMC）。`XDsdt` 由安装器回填，`Dsdt` 可能由安装器为 4 GiB 以下的表派生，OS 以 `XDsdt` 为准。`FirmwareCtrl/XFirmwareCtrl=0`、无 FACS。SCI、SMI、PM/GPE 块及长度、Sleep Control/Status GAS 全零。`RESET_REG_SUP` 清零，`ResetReg/ResetValue` 全零。`LOW_POWER_S0_IDLE_CAPABLE` 清零。 |

根表与 FADT 的物理地址需按最终内存表校验。RSDP、XSDT、FADT、DSDT 应在正常分配的 ACPI 表内存中，排除 FD XIP、GOP、BL31 和临时 Loader 缓冲区。所有 SDT 的二进制边界以 `Header.Length` 为准，计算 checksum 时包括未知或未使用的尾字段。板上 reset 走 PSCI，SP805 是两阶段硬件看门狗，不用其地址构造单写 FADT Reset GAS。无 `_S0W`、`_S3`、`_S4`、`_S5` 和虚构 Sleep GAS 的首轮电源配置只用于运行态。 [UEFI/Linux Arm64 ACPI](https://docs.kernel.org/arch/arm64/arm-acpi.html) · [FADT 规范](https://uefi.org/specs/ACPI/6.6/05_ACPI_Software_Programming_Model.html#fixed-acpi-description-table-fadt)

`TableHeader.h`：

```c
#ifndef HG680KD_TABLE_HEADER_H
#define HG680KD_TABLE_HEADER_H

#include <Base.h>
#include <IndustryStandard/Acpi65.h>

#define HG_ACPI_HEADER(Signature, Type, Revision) \
  { (Signature), sizeof (Type), (Revision), 0, \
    { 'H', 'G', '6', '8', '0', 'K' }, \
    SIGNATURE_64 ('H', 'G', '6', '8', '0', 'K', 'D', ' '), \
    1, SIGNATURE_32 ('H', 'G', 'K', 'D'), 1 }

#define HG_UART_NAME "\\_SB.UAR0"
#define HG_UART_GAS  { 0, 32, 0, 3, 0xf8b00000ULL }

#endif
```

`Facp.aslc`：

```c
#include "TableHeader.h"

STATIC EFI_ACPI_6_5_FIXED_ACPI_DESCRIPTION_TABLE mFadt = {
  .Header = HG_ACPI_HEADER (SIGNATURE_32 ('F', 'A', 'C', 'P'),
                            EFI_ACPI_6_5_FIXED_ACPI_DESCRIPTION_TABLE, 6),
  .Flags = BIT20 | BIT6 | BIT5 | BIT4,
  .ArmBootArch = BIT0,
  .MinorVersion = 5,
};

VOID *ReferenceAcpiTable (VOID) { return &mFadt; }
```

### 2.2 MADT `APIC` 与 GTDT

Hi3798MV320 在本板为四核 **Cortex-A55 + GICv3**。GICD 为 `0xf1000000`，CPU 接口走 `ICC_*` 系统寄存器。四核实测 GICR 窗口如下，`CpuInterfaceNumber/GICC PhysicalBaseAddress/GICV/GICH` 为零。MADT 每核 `GICC Type=0x0b`、Length `82`、Flags `1`，维护中断 `25`（PPI 9，电平高，flags bit2 清零）。首个 GICC 是启动核。PMU GSIV 暂为零，留待确认可路由的非安全 PMU 中断。采用描述每核地址的 GICC 形式，先不发布要求统一 always-on 证明的独立 GICR discovery 结构。观察 `GICR_TYPER.Affinity_Value`、`Last` 和 `WAKER` 实测值。如果后续验证允许采用单个 discovery entry，则发布 Type `0x0e`，基址 `0xf1040000`、长度 `0x80000`，同时把所有 GICC 的 `GICRBaseAddress` 置零并全量复验。 [DTS](src/hi3798mv320-fiberhome-hg680kd-arm64.dts) · [GICR 实测](logs/498-qemu-kvm-ram-boot-final.txt) · [MADT 规范](https://uefi.org/specs/ACPI/6.6/05_ACPI_Software_Programming_Model.html#multiple-apic-description-table-madt)

| GICC ACPI UID | DSDT | MPIDR affinity | GICR |
| ---: | --- | ---: | ---: |
| 0 | `\_SB.CPU0` | `0x000` | `0xf1040000` |
| 1 | `\_SB.CPU1` | `0x100` | `0xf1060000` |
| 2 | `\_SB.CPU2` | `0x200` | `0xf1080000` |
| 3 | `\_SB.CPU3` | `0x300` | `0xf10a0000` |

`Madt.aslc`：

```c
#include "TableHeader.h"

#pragma pack(1)
typedef struct {
  EFI_ACPI_6_5_MULTIPLE_APIC_DESCRIPTION_TABLE_HEADER Header;
  EFI_ACPI_6_5_GIC_STRUCTURE Cpu[4];
  EFI_ACPI_6_5_GIC_DISTRIBUTOR_STRUCTURE Distributor;
} HG_MADT;
#pragma pack()

#define HG_GICC(Uid, Affinity, Redistributor) { \
  .Type = EFI_ACPI_6_5_GIC, \
  .Length = sizeof (EFI_ACPI_6_5_GIC_STRUCTURE), \
  .AcpiProcessorUid = (Uid), .Flags = BIT0, \
  .VGICMaintenanceInterrupt = 25, \
  .GICRBaseAddress = (Redistributor), .MPIDR = (Affinity) \
}

STATIC_ASSERT (sizeof (HG_MADT) == 396, "HG680KD MADT layout");
STATIC HG_MADT mMadt = {
  .Header = {
    .Header = HG_ACPI_HEADER (SIGNATURE_32 ('A', 'P', 'I', 'C'), HG_MADT, 6),
  },
  .Cpu = {
    HG_GICC (0, 0x000, 0xf1040000ULL),
    HG_GICC (1, 0x100, 0xf1060000ULL),
    HG_GICC (2, 0x200, 0xf1080000ULL),
    HG_GICC (3, 0x300, 0xf10a0000ULL),
  },
  .Distributor = {
    .Type = EFI_ACPI_6_5_GICD,
    .Length = sizeof (EFI_ACPI_6_5_GIC_DISTRIBUTOR_STRUCTURE),
    .PhysicalBaseAddress = 0xf1000000ULL,
    .GicVersion = EFI_ACPI_6_5_GIC_V3,
  },
};

VOID *ReferenceAcpiTable (VOID) { return &mMadt; }
```

GTDT 无计数器频率字段。24 MHz 来自每核 `CNTFRQ_EL0` 和 DTS，Linux 侧同时核对 `arch_sys_counter` 与实际节拍。ACPI 的 GSI 用 GIC INTID（PPI 号码加 16，SPI 号码加 32）。首轮所有 timer flags `0x0`，位 0 为 level、位 1 为 active-high，位 2 仅在最深可宣告电源状态下具备唤醒证据后才置位。Secure EL1 中断为拓扑描述，非安全实验不访问其寄存器。MMIO counter bases 用 `MAX_UINT64` 表示未提供，只有系统寄存器定时器。SP805 与 Generic Watchdog 的寄存器协议不同，GTDT 平台定时器数为零。 [DTS 定时器](src/hi3798mv320-fiberhome-hg680kd-arm64-kvm-test.dts) · [GTDT 规范](https://uefi.org/specs/ACPI/6.6/05_ACPI_Software_Programming_Model.html#generic-timer-description-table-gtdt)

| 定时器 | DTS PPI | GTDT GSI | 触发与极性 |
| --- | ---: | ---: | --- |
| Secure EL1 physical | 13 | 29 | Level / ActiveHigh |
| Non-Secure EL1 physical | 14 | 30 | Level / ActiveHigh |
| EL1 virtual | 11 | 27 | Level / ActiveHigh |
| Non-Secure EL2 physical | 10 | 26 | Level / ActiveHigh |
| EL2 virtual（GTDT rev. 3） | 12 | 28 | Level / ActiveHigh |

`Gtdt.aslc`：

```c
#include "TableHeader.h"

STATIC EFI_ACPI_6_5_GENERIC_TIMER_DESCRIPTION_TABLE mGtdt = {
  .Header = HG_ACPI_HEADER (SIGNATURE_32 ('G', 'T', 'D', 'T'),
                            EFI_ACPI_6_5_GENERIC_TIMER_DESCRIPTION_TABLE, 3),
  .CntControlBasePhysicalAddress = MAX_UINT64,
  .SecurePL1TimerGSIV = 29,
  .NonSecurePL1TimerGSIV = 30,
  .VirtualTimerGSIV = 27,
  .NonSecurePL2TimerGSIV = 26,
  .CntReadBasePhysicalAddress = MAX_UINT64,
  .VirtualPL2TimerGSIV = 28,
};

VOID *ReferenceAcpiTable (VOID) { return &mGtdt; }
```

### 2.3 SPCR 与 DBG2

板上 UART0 的 PL011 位于 `0xf8b00000`，窗口 4 KiB，UART/APB 75 MHz，板级 SPI 49 / GSI 81，电平高。主机 USB-TTL 适配器在本机枚举为 COM4。目标 BCD 的逻辑调试端口 `1` 和 DBG2 第 `0` 项是独立编号，串口线由两侧固件或工具各自选择。先保持 115200、8N1、无流控。SPCR 是 EMS 配置，DBG2 是 Windows KD transport 枚举，DBG2 格式无 IRQ/波特率字段。UART IRQ 写入 SPCR 并在 DSDT `_CRS` 对应为 Level/ActiveHigh。首选 SPCR rev.4 记录实际 UART 频率和命名空间。若固定旧版 Windows 对 rev.4 存在可复现的解析差异，可单独测试 rev.2、80 字节格式，将 `UartClockHz` 对应的旧保留字段清零，移除 rev.4 尾部。核对实际线速及早期 PL011 transport 是否采纳固件时钟或初始分频。 [COM4 硬件](EDK2-BRINGUP-PLAN.md#最小硬件) · [SPCR 格式](https://learn.microsoft.com/en-us/windows-hardware/drivers/bringup/serial-port-console-redirection-table) · [DBG2 格式](https://learn.microsoft.com/en-us/windows-hardware/drivers/bringup/acpi-debug-port-table)

`Spcr.aslc`：

```c
#include "TableHeader.h"

#pragma pack(1)
typedef struct {
  EFI_ACPI_DESCRIPTION_HEADER Header;
  UINT8 InterfaceType;
  UINT8 Reserved[3];
  EFI_ACPI_6_5_GENERIC_ADDRESS_STRUCTURE BaseAddress;
  UINT8 InterruptType;
  UINT8 LegacyIrq;
  UINT32 Gsi;
  UINT8 ConfiguredBaud;
  UINT8 Parity;
  UINT8 StopBits;
  UINT8 FlowControl;
  UINT8 TerminalType;
  UINT8 Language;
  UINT16 PciDeviceId;
  UINT16 PciVendorId;
  UINT8 PciBus;
  UINT8 PciDevice;
  UINT8 PciFunction;
  UINT32 PciFlags;
  UINT8 PciSegment;
  UINT32 UartClockHz;
  UINT32 PreciseBaud;
  UINT16 NamespaceLength;
  UINT16 NamespaceOffset;
  CHAR8 Namespace[sizeof (HG_UART_NAME)];
} HG_SPCR;
#pragma pack()

STATIC_ASSERT (OFFSET_OF (HG_SPCR, Namespace) == 88, "SPCR namespace offset");
STATIC HG_SPCR mSpcr = {
  .Header = HG_ACPI_HEADER (SIGNATURE_32 ('S', 'P', 'C', 'R'), HG_SPCR, 4),
  .InterfaceType = 0x03,
  .BaseAddress = HG_UART_GAS,
  .InterruptType = 0x08,
  .Gsi = 81,
  .ConfiguredBaud = 7,
  .StopBits = 1,
  .PciDeviceId = 0xffff,
  .PciVendorId = 0xffff,
  .UartClockHz = 75000000,
  .NamespaceLength = sizeof (HG_UART_NAME),
  .NamespaceOffset = OFFSET_OF (HG_SPCR, Namespace),
  .Namespace = HG_UART_NAME,
};

VOID *ReferenceAcpiTable (VOID) { return &mSpcr; }
```

`Dbg2.aslc`：

```c
#include "TableHeader.h"
#include <IndustryStandard/DebugPort2Table.h>

#pragma pack(1)
typedef struct {
  EFI_ACPI_DBG2_DEBUG_DEVICE_INFORMATION_STRUCT Info;
  EFI_ACPI_6_5_GENERIC_ADDRESS_STRUCTURE BaseAddress;
  UINT32 AddressSize;
  CHAR8 Namespace[sizeof (HG_UART_NAME)];
} HG_DEBUG_PORT;

typedef struct {
  EFI_ACPI_DEBUG_PORT_2_DESCRIPTION_TABLE Header;
  HG_DEBUG_PORT Port;
} HG_DBG2;
#pragma pack()

STATIC_ASSERT (sizeof (HG_DBG2) == 92, "DBG2 layout");
STATIC HG_DBG2 mDbg2 = {
  .Header = {
    .Header = HG_ACPI_HEADER (SIGNATURE_32 ('D', 'B', 'G', '2'), HG_DBG2, 0),
    .OffsetDbgDeviceInfo = OFFSET_OF (HG_DBG2, Port),
    .NumberDbgDeviceInfo = 1,
  },
  .Port = {
    .Info = {
      .Length = sizeof (HG_DEBUG_PORT),
      .NumberofGenericAddressRegisters = 1,
      .NameSpaceStringLength = sizeof (HG_UART_NAME),
      .NameSpaceStringOffset = OFFSET_OF (HG_DEBUG_PORT, Namespace),
      .PortType = EFI_ACPI_DBG2_PORT_TYPE_SERIAL,
      .PortSubtype = EFI_ACPI_DBG2_PORT_SUBTYPE_SERIAL_ARM_PL011_UART,
      .BaseAddressRegisterOffset = OFFSET_OF (HG_DEBUG_PORT, BaseAddress),
      .AddressSizeOffset = OFFSET_OF (HG_DEBUG_PORT, AddressSize),
    },
    .BaseAddress = HG_UART_GAS,
    .AddressSize = 0x1000,
    .Namespace = HG_UART_NAME,
  },
};

VOID *ReferenceAcpiTable (VOID) { return &mDbg2; }
```

### 2.4 DSDT 与双 xHCI 接管

`Dsdt.asl` 中两个 xHCI 使用同一实验用板级 `_HID`，以 `_UID` 区分，`_CID="PNP0D10"` 提供 inbox 匹配。这遵循微软 SoC USB 的板级 `_HID` 加标准 `_CID` 约定。`HISI0320` 是本方案的有效格式实验标识，正式发布需核实分配。检查两路 xHCI Extended Capabilities 与目标 build 的 `USBXHCI.inf`。若控制器缺少标准 xHCI 调试能力，核对该 build 对无调试能力标识 `PNP0D15` 的匹配并复测。串口 KD 独立使用 PL011。双 xHCI 为非一致性 DMA，显式 `_CCA=0`，由目标驱动和 Windows DMA API 为 common buffer、streaming DMA 选择正确的缓存处理。 [Windows SoC xHCI 命名约定](https://learn.microsoft.com/en-us/windows-hardware/drivers/bringup/other-acpi-namespace-objects) · [Windows 设备 ID](https://learn.microsoft.com/en-us/windows-hardware/drivers/bringup/device-management-namespace-objects) · [Windows DMA common buffer](https://learn.microsoft.com/en-us/windows-hardware/drivers/ddi/wdm/nc-wdm-pallocate_common_buffer) · [板级 xHCI 初始化](edk2/Hg680kdPkg/UsbHostDxe/UsbHost.c)

```asl
DefinitionBlock ("", "DSDT", 2, "HG680K", "HG680KD ", 0x00000001)
{
    Scope (\_SB)
    {
        Device (CPU0)
        {
            Name (_HID, "ACPI0007")
            Name (_UID, Zero)
        }
        Device (CPU1)
        {
            Name (_HID, "ACPI0007")
            Name (_UID, One)
        }
        Device (CPU2)
        {
            Name (_HID, "ACPI0007")
            Name (_UID, 2)
        }
        Device (CPU3)
        {
            Name (_HID, "ACPI0007")
            Name (_UID, 3)
        }

        Device (UAR0)
        {
            Name (_HID, "ARMH0011")
            Name (_UID, Zero)
            Name (_CRS, ResourceTemplate ()
            {
                Memory32Fixed (ReadWrite, 0xF8B00000, 0x00001000)
                Interrupt (ResourceConsumer, Level, ActiveHigh, Exclusive) { 81 }
            })
        }

        Device (XHC0)
        {
            Name (_HID, "HISI0320")
            Name (_CID, "PNP0D10")
            Name (_UID, Zero)
            Name (_CCA, Zero)
            Name (_CRS, ResourceTemplate ()
            {
                Memory32Fixed (ReadWrite, 0xF98A0000, 0x00010000)
                Interrupt (ResourceConsumer, Level, ActiveHigh, Exclusive) { 96 }
            })
        }

        Device (XHC1)
        {
            Name (_HID, "HISI0320")
            Name (_CID, "PNP0D10")
            Name (_UID, One)
            Name (_CCA, Zero)
            Name (_CRS, ResourceTemplate ()
            {
                Memory32Fixed (ReadWrite, 0xF9890000, 0x00010000)
                Interrupt (ResourceConsumer, Level, ActiveHigh, Exclusive) { 95 }
            })
        }
    }
}
```

| 控制器 | 实机连接与资源 | Windows 接管需验证 |
| --- | --- | --- |
| `XHC0` | 专用 host，`0xf98a0000` / 64 KiB，SPI 64 / INTID 96。基线 SanDisk 在根端口 2。 | 先接独立 Windows 测试盘。验证中断到达、标准 xHCI reset 后端口和枚举恢复、NTFS 盘符可见、读写复核。 |
| `XHC1` | DWC3 OTG 切 host，`0xf9890000` / 64 KiB，SPI 63 / INTID 95。基线键盘在根端口 1。 | 验证 DWC3 host 模式跨 `HCRST` 保持，根端口连通，键鼠枚举、拔插及 U 盘复测。 |

板级 `UsbHostDxe` 继续负责 PHY、时钟/复位和 OTG host 起始序列。首轮只描述固件能维持的 D0 状态，省略 `_PR0`、`_PS0`、`_PR3` 和唤醒对象。需要 OS 管控电源时，将 `_PR0` 实现为真实 `PowerResource` 引用的 Package，并以 `_ON/_OFF/_STA` 或真实 `_PSx` 方法实现板级时序。先验证 `HCRST`、热插拔及 USB 选择性挂起对 host mode 和 PHY 的影响，再启用该描述。必要的 DMA window、PHY 或复位 quirk 由实测决定是否需要 ARM64 签名板级驱动。首轮 ACPI 对应物理 USB 2.0 链路，逻辑 xHCI 能力与物理 SuperSpeed 连线分别记录。 [第 4 阶段 PHY 与 DMA 证据](EDK2-BRINGUP-PLAN.md#phy电源与-dma)

EBS 前保存两路 PHY/CRG、`USBCMD`、`USBSTS`、`PORTSC` 和 xHCI ownership 摘要。上游 `XhcExitBootService` 停止轮询和控制器并释放 BIOS ownership。验证每路 `HCHalted=1`、中断停发且无引用可回收内存的活动 DMA，尤其检查 EDK II 非 PCI 桥接恢复原始属性及 `XhcHaltHC()` 返回失败时的行为。若超时，先修交接和内存保留，再让 Windows 走带 IRQ 的 DMA 枚举。固件预初始化仍需保持板级时钟、PHY 和 VBUS 可用。已有 Linux 日志证明专用口 GSI 96 为电平 IRQ，双口 UEFI 基线走轮询，OTG 口的 GSI 95 路由应在 Round 1 独立实测。 [固定上游 XhciDxe](https://github.com/tianocore/edk2/blob/fbe0805b2091393406952e84724188f8c1941837/MdeModulePkg/Bus/Pci/XhciDxe/Xhci.c) · [Linux IRQ 记录](logs/308-bt-h5-runtime-settings.txt)

### 2.5 扩展表边界

首轮以这组根表、五张静态数据表和 DSDT 验证启动。若 Linux 要求 CPU 拓扑表，可增加 PPTT rev.3，描述一个物理 package 和四个同构叶节点，叶节点的 `ACPI Processor ID valid` 置位并对应 UID 0–3，缓存拓扑先由实测补齐。仅有 ARM Generic Timer 和标准 GIC 时，暂不提供需要 HAL extension 的 CSRT。IORT、MCFG、TPM2、BGRT、FPDT、WDAT 和 ACPI Time and Alarm Device 各自依实际硬件、固件接口和目标版本要求评估。`_SB` 下暂不描述 GPU 加速、eMMC、Wi-Fi、以太网、音频和温控。正式发布前须完成热管理和电源验收，首轮桌面仅开展短时受控测试。 [Windows ACPI 表要求](https://learn.microsoft.com/en-us/windows-hardware/drivers/bringup/acpi-system-description-tables) · [Linux Arm64 ACPI 表清单](https://docs.kernel.org/arch/arm64/arm-acpi.html)

本文骨架已在主机临时目录做静态验证。DSDT 用 ACPICA `iasl 20260408` 编译为 379 字节 AML，零错误、零警告，并通过反编译。五个 ASLC 用 AArch64 GCC 与固定 EDK II 头文件编译，并用 BaseTools `GenFw -c` 验证提取。按 `Header.Length` 截取和补测试 checksum 后，ACPICA 均能解码。长度依次为 FACP 276、APIC 396、GTDT 104、SPCR 98、DBG2 92 字节。FDF 打包、RSDP/XSDT 发布、FADT 地址回填和 OS 解析属于 Round 1 的集成实测。

## 3. 独立 USB 测试盘部署

### 3.1 无损备份与介质隔离

推荐直接保留原盘作为回退介质。若需完整备份，在独立 Linux 或取证工作站停用自动挂载，原盘卸载所有分区并停用其 swap，通过硬件写保护器接入为佳。以下示例中的 by-id 必须人工替换为核实过的原盘整盘标识，备份目的路径必须位于另一块磁盘。

```bash
src=/dev/disk/by-id/usb-REPLACE_WITH_ORIGINAL_DISK_ID
img=/mnt/backup/hg680kd-linux-usb.img
lsblk -o PATH,SIZE,RO,TYPE,TRAN,MODEL,SERIAL,PTTYPE,PARTTYPE,PARTUUID,FSTYPE,MOUNTPOINTS "$src"
swapon --show
sudo blockdev --setro "$src"
sudo blockdev --getro "$src"
sudo blockdev --getsize64 "$src"
sudo sfdisk --dump "$src" | tee "${img}.partition-table.txt"
sudo dd if="$src" of="$img" bs=4M iflag=fullblock oflag=excl conv=fsync status=progress
stat -c '%s bytes' "$img"
sha256sum "$img" | tee "${img}.sha256"
sudo sha256sum "$src"
```

对照整盘字节数和 SHA256，记录磁盘型号、序列号与 GPT。备份应包含主/备 GPT 及全部分区，现有 `boot.img` CRC 和备份文件可再用来校验。保留原盘离线。回退时拔下测试盘和 RAM overlay，断电重启后恢复原 U 盘，观察原厂默认路径；如要验证镜像恢复，写入另一块专用备份恢复盘。 [原盘回退数据](UBOOT-USB-BOOT.md)

### 3.2 介质、GPT 和 WIM

1. 用 Microsoft Windows 11 ARM64 ISO 或合法的 Windows 10 ARM64 许可/OEM 介质，校验原始 SHA256、版本、更新号、索引和 `Architecture : arm64`。记录 `bootmgfw.efi`、`winload.efi`、`ntoskrnl.exe` 版本，保持同一 build/更新级别。用与目标镜像匹配或更新且兼容的 ADK DISM、BCDBoot、BCDEdit，使用管理员 `cmd.exe`。若 `sources` 只有 `install.esd`，先用 `DISM /Get-WimInfo` 选择源索引，再用 `/Export-Image /SourceImageFile:... /SourceIndex:... /DestinationImageFile:... /Compress:max /CheckIntegrity` 导出到主机。 [Microsoft Windows 11 ARM64 ISO](https://www.microsoft.com/en-us/software-download/windows11arm64) · [Arm64 ADK 指南](https://learn.microsoft.com/en-us/windows-hardware/manufacture/desktop/arm64-device-manufacturing?view=windows-11)
2. 在主机拔除原 Linux U 盘及其他可移除盘。使用单独测试盘，建议 ≥128 GB 的 USB SSD 或高耐久 U 盘，优先选择可稳定走 USB 2.0 BOT 的桥接器或设备。先在管理员 PowerShell 用 `Get-Disk | Format-Table Number,FriendlyName,SerialNumber,BusType,Size,PartitionStyle`，对照插拔前后枚举。确认测试盘编号、序列号和容量，确保 `S:`、`W:` 未占用。建立 512 MiB FAT32 真 ESP、16 MiB MSR、其余 NTFS 系统卷。首轮可以省略恢复分区，后续按 Microsoft 布局为 WinRE 留空间。 [微软 UEFI/GPT 布局](https://learn.microsoft.com/en-us/windows-hardware/manufacture/desktop/configure-uefigpt-based-hard-drive-partitions?view=windows-11)
3. `diskpart` 中先执行 `list disk`、`select disk <TEST_DISK_NUMBER>`、`detail disk`。仅在 `detail disk` 已核实为测试盘且其数据可清理时，继续执行以下命令。`clean` 会移除所选盘的分区信息。

```text
clean
convert gpt
create partition efi size=512
format quick fs=fat32 label=WOA_ESP
assign letter=S
create partition msr size=16
create partition primary
format quick fs=ntfs label=WOA_OS
assign letter=W
list partition
list volume
exit
```

4. 在主机上确认 `S:`、`W:` 同属于独立测试盘。以下 `N` 替换为实际 ARM64 索引。每步检查退出码，出错即停止。WIM 在主机或技术介质上，NTFS 上放展开后的系统文件，ESP 放引导文件。必要时对 `W:\` 用 DISM 离线注入与目标 build 匹配且已签名的 ARM64 INF。

```bat
dism /Get-WimInfo /WimFile:D:\sources\install.wim /Index:N
dism /Apply-Image /ImageFile:D:\sources\install.wim /Index:N /ApplyDir:W:\ /CheckIntegrity
dism /Image:W:\ /Get-Drivers /All /Format:Table
bcdboot W:\Windows /s S: /f UEFI /v
dir S:\EFI\Microsoft\Boot\bootmgfw.efi
dir S:\EFI\Boot\bootaa64.efi
bcdedit /store S:\EFI\Microsoft\Boot\BCD /enum all /v
```

从 BCD 核对 `{bootmgr}`、目标 OS loader 的 `device`、`osdevice` 与 `\Windows\System32\winload.efi`。`/s` 显式指定测试盘 ESP，避免写技术机的 NVRAM 启动项。`\EFI\Boot\BOOTAA64.EFI` 是 AArch64 可移动介质入口；若未生成，先校验源 AA64 `bootmgfw.efi`，再复制到这个入口。首启优先用 Shell `map -r` 后按 GPT ESP GUID 找到 `FSn:`，显式运行 `FSn:\EFI\Microsoft\Boot\bootmgfw.efi`。预期设备路径和 loader 列表应含 ESP 与同盘 NTFS。Windows 10/11 的普通 ARM64 桌面完整 USB 启动属于本项目实验，Windows To Go 已于 Windows 10 2004 移除。优先用直接 NTFS 方案，避免额外 VHDX 启动栈变量。 [DISM 镜像部署](https://learn.microsoft.com/en-us/windows-hardware/manufacture/desktop/capture-and-apply-windows-using-a-single-wim?view=windows-11) · [BCDBoot 选项](https://learn.microsoft.com/en-us/windows-hardware/manufacture/desktop/bcdboot-command-line-options-techref-di?view=windows-11) · [Windows To Go 状态](https://learn.microsoft.com/en-us/windows/deployment/planning/windows-to-go-overview)

对 USB 根盘启动先核对目标镜像实际 `USBXHCI`、`Ucx01000`、`USBHUB3`、`USBSTOR`／`UASPStor`、Disk、PartMgr、NTFS 的 INF/服务、StartOverride 和启动组。用 WinPE 查清设备走 BOT 或 UASP，再检查内核断点是否实际装载对应驱动。必要时按 INF `BootFlags` 的 USB disk `0x4`、USB 3.x 控制器 `0x10` 和目标 build 实际行为验证所需的 boot promotion，仅调整证据指向的签名驱动和启动场景。可在支持 `Microsoft-Windows-PartitionManager` 该组件的镜像上离线设置 SAN Policy `4` 作为额外保护，主保护仍是原盘物理移除及 eMMC 无 OS 枚举。 [微软 BootFlags](https://learn.microsoft.com/en-us/windows-hardware/drivers/install/specifying-driver-load-order) · [SAN policy](https://learn.microsoft.com/en-us/windows-hardware/manufacture/desktop/winpe-storage-area-network--san--policy?view=windows-11)

### 3.3 可选的 VHDX 路径

已通过直接 NTFS 路径后，才在另一张实验镜像上测 native VHDX。独立盘 ESP 为 `S:`，外层 NTFS 为 `W:`。新建固定大小的 `W:\HG680KD.vhdx`，内层分区用 `V:`。例如在 DiskPart 中执行以下步骤，再写入镜像和 BCD。外层还需给 page file 留空间。

```text
create vdisk file=W:\HG680KD.vhdx maximum=65536 type=fixed
select vdisk file=W:\HG680KD.vhdx
attach vdisk
convert gpt
create partition primary
format quick fs=ntfs label=WOA_VHDX
assign letter=V
exit
```

```bat
dism /Apply-Image /ImageFile:D:\sources\install.wim /Index:N /ApplyDir:V:\ /CheckIntegrity
bcdboot V:\Windows /s S: /f UEFI /v
bcdedit /store S:\EFI\Microsoft\Boot\BCD /enum all /v
```

在 VHDX 仍挂载时核对 OS loader 的 `device`、`osdevice` 均指向外层盘上的 `vhd=[W:]\HG680KD.vhdx`。若 BCDBoot 生成的是 `partition=V:`，对这个确定的 loader GUID 分别用 `/set {GUID} device vhd=[W:]\HG680KD.vhdx` 和 `/set {GUID} osdevice vhd=[W:]\HG680KD.vhdx` 修正。再次核对 `detecthal`（如该 build 需要）、ESP 和 loader，并通过 DiskPart `select vdisk file=...`、`detach vdisk` 安全卸载。VHDX 与主机/虚拟机的预检只验证镜像。原生 USB VHDX 仍依赖 Windows 首次挂载外层盘及其原生 VHD 启动支持。 [微软 Native Boot 要求](https://learn.microsoft.com/en-us/windows-hardware/manufacture/desktop/deploy-windows-on-a-vhd--native-boot?view=windows-11) · [VHDX 启动示例](https://learn.microsoft.com/en-us/windows-hardware/manufacture/desktop/boot-to-vhd--native-boot--add-a-virtual-hard-disk-to-the-boot-menu)

### 3.4 Windows 11 安装程序检查的离线实验

直接 `DISM /Apply-Image` 路径本身不运行 ISO Windows Setup 的前置资格检查。若专门复现 Windows Setup 入口，把 `boot.wim` 复制到主机可写目录并校验，先查出 Setup 映像的索引，再将三项实验开关写到 **Setup WinPE** 的 `SYSTEM` hive。`W:\Windows\System32\Config\SYSTEM` 是已展开系统的 hive，不能替代运行 Setup 的 WinPE hive。以下操作仅针对镜像副本，`N` 为 Setup 索引，常见为 `2`。

```bat
mkdir C:\woa\mount
copy D:\sources\boot.wim C:\woa\boot.wim
attrib -R C:\woa\boot.wim
dism /Get-WimInfo /WimFile:C:\woa\boot.wim
dism /Mount-Image /ImageFile:C:\woa\boot.wim /Index:N /MountDir:C:\woa\mount
reg load HKLM\WOA_SETUP C:\woa\mount\Windows\System32\Config\SYSTEM
reg add HKLM\WOA_SETUP\Setup\LabConfig /v BypassTPMCheck /t REG_DWORD /d 1 /f
reg add HKLM\WOA_SETUP\Setup\LabConfig /v BypassSecureBootCheck /t REG_DWORD /d 1 /f
reg add HKLM\WOA_SETUP\Setup\LabConfig /v BypassRAMCheck /t REG_DWORD /d 1 /f
reg query HKLM\WOA_SETUP\Setup\LabConfig
reg unload HKLM\WOA_SETUP
dism /Unmount-Image /MountDir:C:\woa\mount /Commit
```

只把有意修改的副本加入独立 Setup 测试介质，选择运行该索引的 BCD 路径，记录它的 SHA256 与 `setupact.log`。`LabConfig` 是随 build 变化的非正式 Setup 行为，须通过该 build 的日志确认生效。它只能影响安装程序预检，无法解决内核的架构、驱动和实际可用 RAM 要求，也不提供 TPM 或 Secure Boot 能力。 [微软公布的系统要求](https://learn.microsoft.com/en-us/windows/whats-new/windows-11-requirements)

## 4. 离线 BCD、EMS 与 COM4 WinDbg

在技术机管理员 `cmd.exe` 核对并备份测试 ESP 的 BCD。示例假定 `{default}` 对应唯一测试 OS loader，多版本时用 `/enum all /v` 得到的实际 GUID 替换。WinPE 的 BCD 也按其实际路径和 OS loader GUID 配置。

```bat
set "BCD=S:\EFI\Microsoft\Boot\BCD"
copy "%BCD%" "%BCD%.before-kd"
bcdedit /store "%BCD%" /enum all /v
bcdedit /store "%BCD%" /dbgsettings SERIAL DEBUGPORT:1 BAUDRATE:115200
bcdedit /store "%BCD%" /bootdebug {bootmgr} on
bcdedit /store "%BCD%" /bootdebug {default} on
bcdedit /store "%BCD%" /debug {default} on
bcdedit /store "%BCD%" /enum all /v
```

核对 `{dbgsettings}` 为 `debugtype Serial`、`debugport 1`、`baudrate 115200`。`/bootdebug {bootmgr}` 调试 Boot Manager，`/bootdebug {default}` 调试 `winload.efi`，`/debug {default}` 调试 `ntoskrnl.exe`。每一阶段都要记录连线和断点结果，`debugport 1` 对唯一 PL011 项是首个候选。若只能连到内核，仍要单独验证该 Boot Manager/Winload build 是否实现对应的 PL011 transport。无连线时先用固件串口与 SPCR/DBG2 转储作对照，并观察 TX 是否切换及波特率是否改变。 [BCDEdit 调试配置](https://learn.microsoft.com/en-us/windows-hardware/drivers/devtest/bcdedit--dbgsettings) · [Boot Debug](https://learn.microsoft.com/en-us/windows-hardware/drivers/devtest/bcdedit--bootdebug) · [ARM64 WinDbg](https://learn.microsoft.com/en-us/windows-hardware/drivers/debugger/debugging-arm64)

只有加载实验 ARM64 驱动时才启用测试签名。驱动文件和包仍使用测试证书签名并在实验镜像建立信任。`nointegritychecks` 只用于已定位到策略的独立诊断，用完即撤回。Secure Boot、代码完整性与 HVCI 对上述选项的有效性分别核对。

```bat
bcdedit /store "%BCD%" /set {default} testsigning on
rem Optional, for a separate controlled integrity-policy test only:
rem bcdedit /store "%BCD%" /set {default} nointegritychecks on
rem Restore these elements to defaults after the test:
rem bcdedit /store "%BCD%" /deletevalue {default} nointegritychecks
rem bcdedit /store "%BCD%" /deletevalue {default} testsigning
```

主机 USB-TTL 按板级电平接 TX/RX/GND，关闭串口终端后把 COM4 交给与调试主机架构相符的 WinDbg。U-Boot TFTP 或 Shell 操作用独占串口终端。启动 Windows 前退出终端，由 WinDbg 监听，然后运行或触发已安排的 Windows 启动。KD 是二进制协议，切换后停掉同一 UART 上的调试打印与 EMS，以免污染数据流。若固件打印和 TFTP 必须由终端完成，可在 Shell 中设短时延启动脚本后切换端口所有者，脚本放在独立测试介质或内置 FV。

```bat
windbg.exe -k com:port=COM4,baud=115200
```

WinDbg 按目标阶段记录 `lm`、`vertarget`、`k` 和异常。到内核后使用 `.symfix C:\woa\symbols`、`.reload`、`lm m nt`，必要时用 `!analyze -v`、`!devnode 0 1`、`!devstack`、`!poaction` 或 `!pte`。用 `g` 放行阶段断点并记录下一个阶段是否连上。 [串口连接手册](https://learn.microsoft.com/en-us/windows-hardware/drivers/debugger/setting-up-a-null-modem-cable-connection) · [测试签名策略](https://learn.microsoft.com/en-us/windows-hardware/drivers/install/the-testsigning-boot-configuration-option)

EMS 使用独立测试 BCD 或恢复副本。关闭 Boot Debug 与 KD 后打开 EMS，并让目标 build 尝试从固件读取 SPCR。在 COM4 用 115200 8N1 终端观察文本。记录 EMS 支持程度与实际可见输出，BCD 字段可由枚举核对，具体 Boot Manager 错误仍以相应启动阶段的 KD、屏幕或日志为准。 [BCDEdit EMS 选项](https://learn.microsoft.com/en-us/windows-hardware/manufacture/desktop/bcdedit-command-line-options?view=windows-11) · [EMS 端口配置](https://learn.microsoft.com/en-us/windows-hardware/drivers/devtest/bcdedit--emssettings)

```bat
bcdedit /store "%BCD%" /bootdebug {bootmgr} off
bcdedit /store "%BCD%" /bootdebug {default} off
bcdedit /store "%BCD%" /debug {default} off
bcdedit /store "%BCD%" /emssettings BIOS
bcdedit /store "%BCD%" /bootems {bootmgr} on
bcdedit /store "%BCD%" /ems {default} on
bcdedit /store "%BCD%" /enum all /v
```

## 5. 三个实施回合与故障定位

### Round 1 · 构建 ACPI 固件并用 Linux 纯 RAM 验表

1. 在独立构建输出目录集成 §2，使用固定 EDK II 和 ACPICA `iasl`。把 `iasl` 放进 `PATH`，先执行 `iasl -we Dsdt.asl`、用 `iasl -d Dsdt.aml` 反编译核对资源，再检查 FDF map 中五个 ACPI RAW section 和 DSDT AML 均已打包，DXE FV 仍能容纳于现有 4 MiB FD。使用项目 `scripts/build_edk2_mv320.sh` 的上游版本、交叉编译器与只读 USB overlay，输出到新目录。保存固件 FD/uImage SHA256、U-Boot RAM CRC32、编译器和 `iasl` 版本。先以 Shell `memmap -sfo` 和 ACPI/SMBIOS 导出程序核对表图、checksum、最终物理范围和 GOP 基线。
2. 复用 RAM BL31 的 EL2 路径，接入 ARM64 EFI-stub Linux `Image`（`CONFIG_EFI=y`、`CONFIG_EFI_STUB=y`、`CONFIG_ACPI=y`、`CONFIG_ARM_GIC_V3=y`、PSCI、arch timer、PL011 console、xHCI platform、USB HID 和 USB storage 内建，MMC/MTD/NVMEM 关闭）。构建内嵌 BusyBox initramfs 并提供 `/init`，只挂载 `proc`、`sysfs`、`devtmpfs` 与 tmpfs。用 TFTP 把 Linux EFI Image 和独立 WoA 固件装入已核对不重叠的 RAM 窗口，保留既有 BL31/FD/GOP 地址。可选 Image 暂存窗口 `[0x10000000,0x14000000)`，按实际文件长度页对齐，通过 SEC memory-allocation HOB 标成 `EfiLoaderData`，使 DXE 在 `LoadImage()` 前不覆盖源文件。用内置 EFI 启动应用从受保护的 SourceBuffer `LoadImage()` / `StartImage()`，把 `acpi=force console=ttyAMA0,115200n8 earlycon=pl011,mmio32,0xf8b00000 efi=debug rdinit=/init` 作为 LoadOptions。由 EFI stub 接收 ACPI Config Table，启动过程不传板级设备 DTB。若 stub 构造最小 `/chosen` FDT，检查其中没有用于回退枚举的板级设备节点。暂存区也应计入 EBS 最终内存对账。 [项目构建规程](EDK2-BRINGUP-PLAN.md#第-4-阶段复现) · [Arm64 Linux ACPI](https://docs.kernel.org/arch/arm64/arm-acpi.html)
3. 从 RAM 系统采集串口日志、`dmesg`、`/proc/iomem`、`/proc/interrupts`、`/sys/firmware/efi/memmap`（配置可用时）、`/sys/firmware/acpi/tables`，用 `acpidump -b` 和 `iasl -d` 保存表与反汇编。验收 ACPI 生效、4 个 CPU online、正确的 GICR affinity、24 MHz、各核 timer tick，并通过压力/定时差测。用专用、可丢弃的 USB 设备验证 XHC0/XHC1 均由 ACPI 匹配，IRQ 95/96 计数随流量增长。检查 EBS 后 GOP 扫描、SP805 关闭、PSCI 冷复位及 §1.2 的 Runtime 物理和虚拟映射探针。采集到的 `/proc/iomem` 和最终 UEFI map 应证明原保留 DDR 与 VDP 扫描区未进入页分配器。Linux xHCI 通过后仍保留 Windows build 的驱动绑定和 DMA 验收。

**出关条件**：同一新固件在至少一次物理冷启动和一次 RAM 复测中通过全部验表、4 核/24 MHz、Runtime 非恒等映射和 EBS 交接。记录 SMBIOS 和当轮仍缺的合规能力。若 Linux 从设备树回退、任一表校验失败、IRQ 不增长、Runtime 异常或保留区被回收，停在 Round 1。

### Round 2 · 独立测试盘、WinPE 和完整 Windows 启动

1. 使用匹配 ADK WinPE add-on，通过 `copype arm64 C:\woa\WinPE` 构建 ARM64 WinPE。可把 `media` 内容复制到另一张独立 ESP 以保留其 WinPE BCD 和 `boot.sdi`／`sources\boot.wim` 路径。先使用精简 WinPE RAM disk，采用不同测试盘或每次只连接一张介质，避免两个回退入口混淆。用 §4 打开各阶段 KD，启动 WinPE 后用 `diskpart` 的只读 `list disk`、`list volume` 和即插即用枚举确认 USB 控制器、HUB 和磁盘栈已接管。WinPE 的 `X:` 来自 RAM，启动成功后还需实际读取测试 USB，区分内核可启动与 USB I/O 可用。 [WinPE RAM disk](https://learn.microsoft.com/en-us/windows-hardware/manufacture/desktop/winpe-intro?view=windows-11)
2. 按 §3 写入独立 Windows GPT 测试盘，按 §4 生成 BCD 和符号日志。用 UEFI Shell 指定 ESP 的 `bootmgfw.efi`。WinDbg 依次追踪 Boot Manager 读取 BCD、Winload 读取 NTFS 与 boot drivers、EBS、Windows HAL 初始化、ACPI namespace、`ntoskrnl.exe`、PnP 启动卷挂载。LCD/HDMI 和 KD 同步记录最后进展。以 Windows 10 候选作为首轮可复现样本，再针对 Windows 11 单独重复；记录各自完整 build，不混用已签名引导组件或符号。
3. WinPE 已读盘但完整系统停在 `0x7B` 时，固定同一端口和介质，检查 Boot Start 驱动实际绑定、BOT/UASP、xHCI reset、GSI 以及 direct-NTFS BCD。若 WinPE 同样失去 USB，优先修固件/ACPI 交接。若两个目标 build 都无 KD 但 UEFI 可跑，先定位 PL011 接管与 Boot Manager 失败状态，再动 USB 或内存配置。

**出关条件**：至少一个固定的零补丁内核 build 能在同一固件上达到 WinPE 内核并读取测试 USB，随后完整系统进入登录/OOBE 并可重启复测。分别记录 Windows 10 和 11 的最远里程碑，失败则保留首次异常、四个 bugcheck 参数、日志和介质镜像散列。

### Round 3 · GOP 桌面与双 xHCI 实机验收

1. 通过 HDMI 采集确认第一次 `bootmgfw.efi` 图形输出、Windows 内核图形输出、登录/OOBE 至桌面全程有信号，验收 1920×1080@60、颜色/步长、无花屏与 underflow。记录运行时实际显示驱动、分辨率和刷新率。通过 Windows 可见的内存信息及调试符号核查 `0x07000000` 仍在保留窗口，像素区未进入普通页分配。
2. 在两个物理插口分别验收 USB 键盘、鼠标、测试 U 盘。系统盘启动时验收另一口持续输入与热插拔，轮换测试盘物理插口再做冷启，记录每个 ACPI 实例的驱动、资源和实际速率。用单独可写介质做大文件双向传输及 SHA256 对比，并发键鼠输入时检查 IRQ、USB reset、I/O 超时和花屏。运行结束验证 PSCI 重启及拔盘回退。将挂起/OOBE 配置和当前耗时单列在结果中。

**出关条件**：同一固定 build 从冷启到桌面可重复，BasicDisplay 维持 1080p60，两路 host 均由 Windows 接管，键鼠与校验过的 USB 存储 I/O 稳定。关机、休眠、唤醒和正式硬件合规分别保留结论。

### 首故障排查表

| 症状 | HG680KD 优先假设 | 现场检查 |
| --- | --- | --- |
| `ACPI_BIOS_ERROR (0xA5)` | RSDP/XSDT 或 `XDsdt` 地址失效、校验和/长度错误、MADT 误报 GIC 版本或 UID、AML 资源格式错误。 | `!analyze -v` 记四参并按参数 1 查子类型。对比 Linux 的 `acpidump`、DSDT 反编译和最终内存表。逐项核对 FADT flags、SMC、MADT 启动核顺序和 UID、GTDT 及 DSDT 资源。 [0xA5](https://learn.microsoft.com/en-us/windows-hardware/drivers/debugger/bug-check-0xa5--acpi-bios-error) |
| `INACCESSIBLE_BOOT_DEVICE (0x7B)` | `osdevice` 指向错误分区、xHCI ACPI 匹配/IRQ/DMA 失败、`HCRST` 丢 PHY/host mode，或 USB 根盘驱动启动过晚。 | 先确认 boot manager/loader 阶段已读 NTFS。对照 WinPE 带相同介质的枚举与读取、`!devnode` 和 `!devstack`、启动驱动加载、`USBSTS`、根端口、INTID 95/96 和 DMA 环。优先用直连 BOT 加直接 NTFS，最后测试 UASP/VHDX。 [0x7B](https://learn.microsoft.com/en-us/windows-hardware/drivers/debugger/bug-check-0x7b--inaccessible-boot-device) |
| `INTERNAL_POWER_ERROR (0xA0)` | PSCI `CPU_ON` 超时、MPIDR 或 GICR 路由错误，亦可能是错误发布的闲置/低功耗资源或 USB 选择性挂起。 | 按 Arg1 子类型定位。`0x100` 优先查 PSCI 返回值、四核 affinity、二级核起始 EL；`0x101–0x103` 优先查 GIC 目标与 IPI 路由；电源 IRP 问题用 `!poaction` 追具体驱动，核对 FADT 与 AML 实际能力。 [0xA0](https://learn.microsoft.com/en-us/windows-hardware/drivers/debugger/bug-check-0xa0--internal-power-error) |
| `MEMORY_MANAGEMENT (0x1A)` | UEFI Range 重叠、GOP/BL31/Runtime 页回收、64 KiB 属性冲突、xHCI EBS 后继续 DMA 或 `_CCA` 错报。 | 按 Arg1 查子类型，保存 PFN/PTE 和首个损坏地址，映射回最终 EFI 描述符。对照 VA 探针和两路 DMA 截止证据，必要时只启用单路 xHCI 复现。 [0x1A](https://learn.microsoft.com/en-us/windows-hardware/drivers/debugger/bug-check-0x1a--memory-management) |
| 黑屏但 KD 存活 | GOP 帧缓冲描述符、BGRX stride/映射属性或 HDMI 时钟维持失败。 | 查 `lm m BasicDisplay`、GOP 参数、G0 活动物理地址、PHY 锁定和外部 HDMI 采集。区分 HDMI 无信号与有信号无像素更新。 |
| 进入 Windows 前停止、无 KD 或定时复位 | PL011 transport/时钟不匹配、Boot Manager 或 BCD 错误、EL 切换/定时器 trap，或 UEFI/SP805 看门狗仍运行。 | 依次核对 Shell 设备路径、AA64 入口、单独 EMS、COM4 实际线速、启动阶段断点和 EBS 标记。比对复位间隔、SP805 寄存器与 EL2/EL1 异常寄存器。 |
