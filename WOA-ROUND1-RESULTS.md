# HG680KD WoA Round 1 实测记录

2026-11-29，按 [WOA-BRINGUP-PLAN.md](WOA-BRINGUP-PLAN.md) 在 HG680KD 上运行 `7.3.6-hg680kd-woa1`。同一组固件和 EFI-stub Linux 完成两次 RAM 复验和一次物理冷启动复验，均经 TFTP 装入 RAM。三次均通过 ACPI、四核、24 MHz、双 xHCI IRQ、GOP 保留区和 Runtime 非恒等地址映射检查，随后经 Linux 重启返回 `fastboot#`。 [首次通过日志摘录](logs/woa-round1/com4-el2-final.txt) · [RAM 复验日志摘录](logs/woa-round1/com4-el2-repeat.txt) · [冷启动复验日志摘录](logs/woa-round1/com4-el2-cold-power.txt)

## 产物与构建

完整构建日志、原始串口记录和预编译镜像保存在本地 `artifacts/woa-round1/`。仓库收录了验收数据、日志摘录和显示采集。

| 产物 | 字节数 | SHA256 | TFTP 地址与实测 RAM CRC32 |
| --- | ---: | --- | --- |
| `hg680kd-woa-round1.uImage` | 4,194,368 | `23145048a468a087a4779c49709599b62d0fa9e57064519cfae0fe0c7059c348` | `0x01ffffc0`，`0a6b2692` |
| `woa1-linux.efi` | 6,828,544 | `bf9c552552dd094e2cba41d90dd7ead734b7c875d9a0c4d3d47fd4760a467920` | `0x10000000`，带 16 字节头的 TFTP 负载 CRC32 `fe262612`，EFI Image 本体 CRC32 `1be00c9e` |
| 已验收 RAM BL31 覆盖层 | 262,144 | `5dd85cb1c7420d145d029546de9ba1fbca5fa40060eb2e8de7633feb58fe940e` | `0x08020000`，`33869343` |

固件以 `HG680KD_WOA_ROUND1=TRUE` 启用独立的 `Build/Hg680kdWoaRound1`，在固定 `edk2-stable202502` 上加入 `AcpiTableDxe`、`AcpiPlatformDxe`、静态表、`SmbiosDxe` 和 RAM 启动应用。GenFw 在提取 `.aslc` 表前会转换 AArch64 链接重定位，因此 ACPI 表模块单独采用 4 KiB 链接对齐。原 USB Shell 基线产物复读 SHA256 仍为 `17b07df68415bcab0c932d9934cd8ce5e337b4628cb20f8ddbb33f80681ef540`。 [构建环境与配置摘要](logs/woa-round1/build-summary.txt) · [Linux 配置输入](scripts/woa-round1/linux.config)

Linux 的 EFI Image 暂存于 `[0x10000000,0x10684000)`，由 SEC 标成 `EfiLoaderData`。启动应用校验 payload CRC 和 ACPI 表链后通过 `LoadImage()`/`StartImage()` 直接进入 EFI stub。日志记录 `Generating empty DTB`，板级设备由 ACPI 枚举。构建关闭了 MMC、MTD、NVMEM 和 `/dev/mem`，initramfs 只挂载 `proc`、`sysfs`、`devtmpfs` 和 tmpfs。 [固件配置](edk2/Hg680kdPkg/Hg680kd.dsc) · [Linux 构建入口](scripts/woa-round1/build_linux.sh)

## 实测数据

| 检查 | 结果 |
| --- | --- |
| ACPI 与 SMBIOS | EFI RSDP `0x7f2f4018` → XSDT `0x7f2f4f18`（76 字节）。FADT `0x7f2f4c18` 的 `XDsdt=0x7f2f4318`。固件核对两种 RSDP checksum、XSDT 与所有子表。Linux 启用 AML 命名空间，系统表中的 `FACP/APIC/GTDT/SPCR/DBG2/DSDT` 已导出、按表长复核 checksum 并经 `iasl` 反编译。Linux 识别 SMBIOS 3.3.0 和 `FiberHome HG680KD`，本轮发布 BIOS、系统两类记录。 |
| 四核与 GICv3 | SEC 实测 EL2，Linux 记录 `All CPU(s) started at EL2` 及 `SMP: Total of 4 processors activated`。MPIDR `0x000/0x100/0x200/0x300`，GICR `0xf1040000/0xf1060000/0xf1080000/0xf10a0000`。 |
| Generic Timer | Linux 报 `24.00MHz (hyp-virt)`，`arch_sys_counter` 为活动 clocksource。固定 CPU 0–3 直接读 `CNTFRQ_EL0` 均为 `24000000`，50 ms 睡眠后的 `CNTVCT_EL0` 增量依次为 `1201293/1246409/1246624/1246636` ticks。 |
| 专用 xHCI `0xf98a0000` | ACPI `HISI0320:00`，GSI 96 Level。SanDisk 位于 USB `1-2`，24 次标准 IN `GET_DESCRIPTOR` 全成功，IRQ 从 145 增至 169。 |
| OTG host xHCI `0xf9890000` | ACPI `HISI0320:01`，GSI 95 Level。CASUE 键盘位于 USB `3-1`，24 次标准 IN `GET_DESCRIPTOR` 全成功，IRQ 从 28 增至 52。 |
| GOP 与内存 | 最终 EFI 描述符中 `[0x07000000,0x07800000)` 为 `Reserved`，Linux `System RAM` 与该窗口无交集。八段原保留区均在最终描述符中，DDR 扣除它们为 2,095,525,888 字节（1,998.449 MiB）。GOP 显存 `0x07000000`、8,294,400 字节、每行 7,680 字节。EBS 后 MS2131 报 1920×1080、VIC 16、RGB 8 bpc，按 TX 148.500 MHz 和 2200×1125 总计计算为 60.000 Hz，画面六色彩条完整。 |
| Runtime | Linux 选择 39-bit VA，使 EFI stub 走 `SetVirtualAddressMap()`。内核共记录 10 段、816 页 Runtime Code/Data 的非恒等映射，例如 `PA 0x7eef0000 → VA 0x20040000`。EBS 前成功读写 RTC 及设置私有变量。Linux 通过 `/dev/efi_test` 在映射后成功执行 `GetTime`、`SetTime`、`QueryVariableInfo`，读回 EBS 前标记，再创建/读回、覆盖/复读、删除。删除后返回 `EFI_NOT_FOUND`。NV 模拟存储 `65508` 字节，剩余 `63864` 字节，单变量最大 `964` 字节。探针报 `RT PASS (0 failures)`。 |
| 复位 | Linux 测完执行 `reboot -f`，COM4 记录经过 BootROM 并拦截原厂 autoboot，停在 `fastboot#`。 |

第二次 RAM 复验的两路 xHCI IRQ 增量、10 段 Runtime 映射和 HDMI 采样值与首轮相同，四核频率均为 24 MHz。 [首轮验收 JSON](logs/woa-round1/com4-el2-final.json) · [复验 JSON](logs/woa-round1/com4-el2-repeat.json) · [产物散列清单](logs/woa-round1/SHA256SUMS)

[实机 DSDT](logs/woa-round1/com4-el2-final.DSDT.dsl) · [实机 MADT](logs/woa-round1/com4-el2-final.APIC.dsl) · [实机 GTDT](logs/woa-round1/com4-el2-final.GTDT.dsl) · [EBS 后 HDMI 采集](logs/woa-round1/com4-el2-final.gop.png)

## 物理冷启动复验

COM4 监听就绪后捕获 `Bootrom start`，拦截原厂自动启动。沿用同一组固件、RAM BL31 覆盖层和 Linux 镜像，TFTP 后三段 RAM CRC32 分别为 `0a6b2692`、`33869343`、`fe262612`，均与 RAM 复验一致。SEC 和 Linux 都确认 EL2。 [冷启动 COM4 日志摘录](logs/woa-round1/com4-el2-cold-power.txt)

| 检查 | 冷启动实测 |
| --- | --- |
| ACPI | `FACP/APIC/GTDT/SPCR/DBG2/DSDT` 的表长、版本和 SHA256 均与 RAM 通过样本一致。 |
| 四核与定时器 | 四核均在 EL2 上线，`CNTFRQ_EL0` 均为 `24000000`。按 CPU 0–3 顺序，50 ms 睡眠后的 `CNTVCT_EL0` 增量为 `1203573/1246415/1246609/1246688` ticks。 |
| 双 xHCI IRQ | 两个设备各完成 24 次标准 IN `GET_DESCRIPTOR`。GSI 96 从 145 增至 169，GSI 95 从 28 增至 52。 |
| GOP 与内存 | 八段 EFI 保留区与 RAM 样本一致，`[0x07000000,0x07800000)` 未进入 Linux `System RAM`。EBS 后采集到 1920×1080、VIC 16、60.000 Hz 和完整六色彩条。 |
| Runtime | 10 段、816 页非恒等映射与 RAM 样本一致。时间读写、变量容量查询、EBS 前标记读回以及变量读写、覆盖、删除与删除后的 `EFI_NOT_FOUND` 均通过，记录 `RT PASS (0 failures)`。 |
| 复位 | `reboot -f` 后再次捕获 BootROM，拦截原厂自动启动，盒子停在 `fastboot#`。 |

验收脚本以状态码 `0` 退出，物理冷启动验收项通过。 [冷启动验收 JSON](logs/woa-round1/com4-el2-cold-power.json) · [冷启动 EBS 后 HDMI 采集](logs/woa-round1/com4-el2-cold-power.gop.png)

## 调试中确认的差异

- 第一版 Linux 的极简配置关闭 `CONFIG_PCI`。该版本 ACPICA 的默认 Region 初始化仍尝试注册 PCI_Config handler，报 `AE_BAD_PARAMETER`。测试内核补 `CONFIG_PCI=y` 后 ACPI 正常装载，本板未发布 PCI 根桥。BusyBox 也需要在 initramfs 构建时生成 applet 链接。 [调试日志摘录](logs/woa-round1/bringup-diagnostics.txt)
- `ARMH0011` 匹配 Linux SBSA 串口驱动，驱动按 32 字节 FIFO 在 IRQ 中送一半 FIFO，实机 COM4 用户态输出丢字。Round 1 的 Linux 私有源码副本按 HG680KD SMBIOS 与 `0xf8b00000` 将 FIFO 设为 16 字节，重跑后串口日志和 AML 导出完整。 [丢字样本](logs/woa-round1/bringup-diagnostics.txt) · [通过日志摘录](logs/woa-round1/com4-el2-final.txt)
- EDK II 在两路均读到 `DebugCapSupOffset=0xffffffff`。实测固件用 `HISI0320` 加 `_CID=PNP0D15` 表示标准 xHCI 无 Debug Capability，两路保持 `_CCA=0`。进入 Round 2 前需在目标 Windows build 核对 inbox INF 对该 CID 的匹配。 [Windows ACPI 设备标识](https://learn.microsoft.com/en-us/windows-hardware/drivers/bringup/device-management-namespace-objects)

## 复现与边界

使用 [EDK II 构建脚本](scripts/build_edk2_mv320.sh) 设置 `HG680KD_WOA_ROUND1=TRUE`，在构建机以 `IASL_PREFIX` 指向 ACPICA 20260408，输出到新的目录。用 `scripts/woa-round1/build_linux.sh BUILD_ROOT OUTPUT_DIR` 生成 Linux EFI Image 和 SHA256 清单。板端验证命令从项目根目录运行，日志名每次换新。

```powershell
$output = 'artifacts/woa-round1/final'
$firmware = 'artifacts/woa-round1/retest/hg680kd-woa-round1.uImage'
python scripts/verify_woa_round1.py $firmware "$output/woa1-linux.efi" `
    "$env:TEMP/hg680kd-bl31-el2-ram.bin" "$output/com4-repeat.log" --capture
```

物理断电复验时增加 `--cold`，等 COM4 日志显示 `Awaiting physical power cycle` 后再重新上电。Linux 提示缺少 PPTT，四核 SMP 和计数器已通过，缓存拓扑留待补表。EFI 切换实测覆盖 Linux EFI stub 及 OS 侧调用，Windows loader 接管和长期变量持久性留在后续回合。

板端使用的命令只涉及易失 U-Boot 环境、从 eMMC 只读装入原厂 BL31、TFTP、RAM CRC 和 `bootm`。原 Linux U 盘只经历设备枚举及标准只读 USB 请求。全程没有原 U 盘分区或文件写入、eMMC 写入、OTP 命令或 `saveenv`。
