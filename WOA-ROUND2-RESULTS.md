# HG680KD WoA Round 2 实测记录

2026-11-29，按 [WOA-BRINGUP-PLAN.md](WOA-BRINGUP-PLAN.md#round-2--独立测试盘winpe-和完整-windows-启动) 开始 ARM64 WinPE 轮次。沿用 `main` 的 `e32c345` 和 Round 1 验收过的两份 RAM 产物。 [Round 1 实测](WOA-ROUND1-RESULTS.md)

独立 EndOfDxe RAM 变体已启动 ARM64 WinPE `10.0.26100.1`。COM4 连入 Boot Manager、Winload 和四核内核。两路 xHCI 和根 HUB 均由 Windows 启动，专用口实测读取 Kingston 通过。OTG 口已枚举键盘，Kingston 换口复读和主机采集 DiskPart 表格待现场操作。

## 测试盘与镜像

主机首次只读枚举时，`J:` 是物理磁盘 8，型号 Kingston DataTraveler 3.0，USB 序列号 `0E8369016DE7`，容量 62,021,173,248 字节，512 字节逻辑扇区。MBR 磁盘签名 `0x5845bfeb`。唯一分区从 LBA 2048 开始，长 62,020,124,672 字节，类型 `0x0c`，文件系统为 FAT32。卷未命名，健康，写入前根目录只有 `System Volume Information`。原引导盘记录为 SanDisk 3.2Gen1，GPT，包含 512 MiB 启动分区、swap 和 F2FS 根分区。主机物理磁盘枚举中未见该 SanDisk。保留 Kingston 原分区布局，新增 WinPE 文件后在主机逐文件回读，93 个文件的 SHA256 均与暂存文件一致。 [原盘 U-Boot 枚举](logs/387-uboot-usb-probe.txt) · [Kingston 回读清单](logs/woa-round2/usb-readback.csv)

主机已有 WinDbg Classic x64 `10.0.22621.2428`。常用工具及镜像目录未找到现成 ARM64 WinPE 或可用的匹配 ADK。使用 Microsoft 签名的 ADK 和 WinPE 加载项 `10.1.26100.9457`，提取至项目本地产物目录。以匹配的 DISM 运行 `copype arm64`。WIM 是 en-US ARM64 WinPE Index 1，内部版本 `10.0.26100.1`。按同套工具的介质生成逻辑使用 WIM 内的 AA64 Boot Manager，两个 EFI 入口字节一致。WIM 只增加 RAM 盘上的只读探测脚本，并在原 `startnet.cmd` 的 `wpeinit` 前后显示标记。内核、Winload 和驱动采用镜像自带文件。 [Microsoft ADK](https://learn.microsoft.com/en-us/windows-hardware/get-started/adk-install) · [copype](logs/woa-round2/copype.txt) · [DISM 记录](logs/woa-round2/media-build.txt)

| 产物或读回文件 | 字节数 | SHA256 |
| --- | ---: | --- |
| Round 1 `hg680kd-woa-round1.uImage` | 4,194,368 | `23145048a468a087a4779c49709599b62d0fa9e57064519cfae0fe0c7059c348` |
| EL2h BL31 RAM 覆盖层 | 262,144 | `5dd85cb1c7420d145d029546de9ba1fbca5fa40060eb2e8de7633feb58fe940e` |
| 原始 ARM64 `winpe.wim` | 327,837,719 | `673bfc827157c76000abedc7ccdc39489cc85d66fe0931a871efe52279bb346e` |
| USB `sources\boot.wim` | 329,040,404 | `e0e56ef4c1f10ef06b622db5f93672df78a6b82782612ff8ed4dee52feb12a56` |
| USB `BOOTAA64.EFI`、`bootmgfw.efi` | 2,622,784 | `6a5aa7f0bcd53267ae551ebe0b667b4a60eb02535b52b53480173f0c2eb8c332` |
| USB `EFI\Microsoft\Boot\BCD` | 16,384 | `12565816577e0c7abfa9fb8162cdc93b04c4069e553ea943f1082b74bad0e41e` |
| USB `Boot\boot.sdi` | 3,170,304 | `cd2c00ce027687ce4a8bdc967f26a8ab82f651c9becd703658ba282ec49702bd` |
| WIM `winload.efi` | 2,936,992 | `fedb4903ee4c4d9654a578b5e73b9740ccca0abc4337f4f11fa7fa3319aafbe1` |
| WIM `ntoskrnl.exe` | 11,241,792 | `d4b87433d6a49ef09ccfc1d76745635d039dfccecfa11e9b4832328c1406e3a7` |
| USB `W2USB.TXT` | 245,760 | `db8c923e9f596d3fab990cb65226d05373274fb82bdcf7dd04729532b56cdaab` |

Boot Manager 文件版本资源为 `10.0.26088.1`，Winload、内核和串口 KD 传输库为 `10.0.26100.1`。上述 Boot Manager、Winload、内核和传输库在主机校验 Microsoft 签名均为有效。镜像内 `usbxhci.inf` 的 `[Generic.NTarm64]` 将 `ACPI\PNP0D15` 绑定到 `Generic_NoDebug.Install`。两路控制器在 Windows 下的实际匹配、资源和状态以板端枚举为准。 [ARM64 INF 摘录](logs/woa-round2/usbxhci-inf.txt)

## 板端运行与证据

BCD 保留 WinPE 的 RAM disk 设备、`\boot\boot.sdi` 和 Winload 路径，对 Boot Manager、Winload 开启 Boot Debug，对内核开启 Kernel Debug。目标串口为逻辑端口 1，115200，主机由 COM4 115200 8N1 交接给 WinDbg，EMS 关闭。 [BCD 枚举](logs/woa-round2/bcd.txt)

| 原基线检查 | 实测 |
| --- | --- |
| COM4／TFTP／EL2h／固件 Shell | 物理冷启动捕获 BootROM。RAM CRC32 为 `0a6b2692` 和 `33869343`，SEC 确认 EL2。Shell 将 Kingston 映射为 `FS0:`，设备路径对应专用 xHCI。 |
| Windows Boot Manager／Winload／内核 KD | 原固件在 Windows Boot Manager 执行前拒载。WinDbg 独占打开 COM4，约 98 秒内未连接或断下。Winload 与内核在此轮未到达。 |
| EBS 后 WinPE RAM 盘 | 原固件轮次无 EBS 或 WinPE 启动证据。 |
| EBS 后专用 xHCI `0xf98a0000`，GSI 96 | Windows 阶段未到达。 |
| EBS 后 OTG xHCI `0xf9890000`，GSI 95 | Windows 阶段未到达。 |

WinPE 探测先显示 `X:` 上的启动标记，再执行只读 `diskpart list disk/list volume` 和 PnP 枚举。读盘探针从非 `X:` 卷将 Kingston 标记文件复制到 `X:`，检查 245,760 字节、4,096 行已知标记及零行其他内容。文件和日志的板端写入目的地均为 WinPE RAM 盘 `X:`。原 SanDisk 在实机试验期间物理隔离，固件和 BL31 仅经 TFTP 写入 RAM。

### 原基线固件的首个阻塞

冷启动后 U-Boot 用易失命令准备 TFTP。在 RAM 清零 Round 1 Linux 负载的 16 字节头，CRC32 回读为 `ecbb4b55`。固件进入 FrontPage，经内置 Boot Manager 选择 UEFI Shell。Shell 在 `VenHw(...,00008AF90000000000)/USB(0x1,0x0)/HD(1,MBR,0x5845BFEB)` 下列出测试文件和 AA64 引导器。这是 EBS 前的固件 FAT I/O。 [原固件 COM4 摘录](logs/woa-round2/baseline-com4.txt)

第一次运行交接脚本后，WinDbg 记录 `Opened \\.\COM4` 和 `Waiting to reconnect...`。关闭 WinDbg 后串口恢复到 `FS0:\>`。随后用独占文本终端分别直接启动 `\EFI\BOOT\BOOTAA64.EFI` 和 `\EFI\Microsoft\Boot\bootmgfw.efi`，两次都读到文件，但 EDK II 记录 `3rd party image ... is deferred to load before EndOfDxe` 并返回 `Access Denied`。未观察到 Windows Boot Manager 执行、读取 BCD 或 Winload 启动。 [原固件 WinDbg 日志](logs/woa-round2/baseline-windbg.txt) · [两条 EFI 入口的拒载记录](logs/woa-round2/baseline-com4.txt)

同一 EDK II 修订版的 `SecurityStubDxe` 在收到 EndOfDxe 事件前推迟外部镜像。基线板级 `PlatformBootManagerBeforeConsole()` 缺少该信号。经确认，开始构建独立 RAM 变体，在该入口完成板级设备连接后发送标准 EndOfDxe 事件。 [EDK II SecurityStubDxe](https://github.com/tianocore/edk2/blob/fbe0805b2091393406952e84724188f8c1941837/MdeModulePkg/Universal/SecurityStubDxe/Defer3rdPartyImageLoad.c) · [RAM 变体补丁](logs/woa-round2/end-of-dxe.patch)

### 独立 EndOfDxe RAM 变体

同一固定 EDK II 版本重编通过。变体 `hg680kd-woa-round2-endofdxe.uImage` 长 4,194,368 字节，SHA256 为 `f3fd6642b4f0b363e9bd29fcea4dbf446738a4ae71d96d0f5c7e5731bdc1e075`。板端 TFTP 后 CRC32 为 `be8108ba`，BL31 覆盖层仍为 `33869343`。固件经 UEFI Shell 发起复位再回到 U-Boot，以 RAM 装载运行。SEC 报告 EL2 和 24 MHz。DXE FV 剩余 3,560 字节。 [变体补丁](logs/woa-round2/end-of-dxe.patch) · [构建记录](logs/woa-round2/variant-build.txt) · [变体散列](logs/woa-round2/firmware-SHA256SUMS)

变体的 BDS 自动从已核对签名 `0x5845BFEB` 的 Kingston 启动 `\EFI\BOOT\BOOTAA64.EFI`。串口显示镜像在 EndOfDxe 后获准加载，并将 `bootmgfw.efi` 装到 `0x10000000`。这一轮由 BDS 启动；原基线的两个拒载结果均通过 Shell 直接启动取得。 [变体 COM4 摘录](logs/woa-round2/variant-com4.txt)

| Windows 阶段 | 主机时间（UTC+8） | 实测 |
| --- | --- | --- |
| Boot Manager | 03:05:23.247 | WinDbg 经 COM4 连入 ARM64 Boot Debugger `26089`，主映像基址 `0x10000000`。 |
| Winload | 03:06:08.266、03:06:20.798 | WinDbg 两次连入 ARM64 Boot Debugger `26100`，主映像基址 `0x02400000`。 |
| Windows 内核 | 03:06:23.201 | WinDbg 连入 ARM64 内核 `26100`，build lab `26100.1.arm64fre.ge_release.240331-1435`，已越过 EFI Boot Services。最早回报 1 核，随后报告 4 核。 |
| 内核手动断入 | 03:08:42.861 | WinDbg 重新连线，手动断入停在 `nt!DbgBreakPoint`，返回 first-chance `0x80000003`。内核基址 `0xfffff803c2750000`，成功读取内核模块和设备树。 |

此次 Boot Manager 和 Winload 阶段均已连线，日志未记录人工断点。Boot Manager 报 en-US MUI 校验和与主文件不符，Winload 报 HardwareConfigurationId 为 NULL GUID，内核启动时 `uiomap` 的 DriverEntry 返回 `0xc00000bb`。这些消息发出后启动继续到 WinPE。 [Windows 三阶段 WinDbg 日志](logs/woa-round2/variant-boot-stages.txt)

### 首次 WinPE RAM 盘启动和专用口读盘

HDMI 实测出现 WinPE 命令行，报告 `Microsoft Windows [Version 10.0.26100.1]` 和 `wpeinit exit code 0`。命令行和目标文件在 RAM 卷 `X:`。探针从测试 USB 的 `C:\W2USB.TXT` 复制文件到 `X:`，回读 245,760 字节，4,096 行标记、零行差异，输出 `USB_READ=PASS`。 [HDMI WinPE 读盘截图](logs/woa-round2/winpe-xhc0-read.png)

内核设备树显示 `ACPI\HISI0320\0` 与 `ACPI\HISI0320\1` 均为 `DeviceNodeStarted`，由 `USBXHCI` 驱动，各有同样已启动的 `USBHUB3` 根 HUB。WinDbg 读到两路实际分配的 64 KiB MMIO 和电平中断。专用口为 `0xf98a0000`／GSI 96，Windows 向量 `0xa00`。OTG 口为 `0xf9890000`／GSI 95，Windows 向量 `0x900`。专用口 `\0` 的 HUB 下，`USB\VID_0951&PID_1666\08606E6B6610E391D717A12B` 经 `USBSTOR` 枚举为 Kingston 磁盘，驱动栈包含 `USBSTOR`、`disk` 和 `partmgr`。同一实例串匹配主机验证记录的磁盘 UniqueId。OTG `\1` 的 HUB 下已启动复合 USB 键盘，待交换两个物理插口复测 Kingston。 [WinPE 第一次内核设备树和驱动栈](logs/woa-round2/winpe-xhc0-kernel.txt)

## 待验证

- WinPE 已自动执行只读 DiskPart 和 PnPUtil，完整输出位于板端 RAM 盘 `X:\W2-PROBE.LOG`。主机已保存 WinDbg PnP 设备树和专用口实际读取截图，DiskPart 表格和 PnPUtil 文本仍待采集。
- 保持 WinPE 在 RAM 运行时交换 Kingston 与键盘，在 OTG 口复读同一测试文件。用 KD 确认 Kingston 已移到 `ACPI\HISI0320\1` 的根 HUB 下，再记录读取结果。
- Windows 已越过 EBS 并完成用户态启动。当前日志未单独截取 Winload 调用 EBS 的返回状态、最终 EFI 内存表或 Windows 发起的 Runtime 虚拟地址切换。
- 完整 Windows 安装、从非 RAM 盘启动以及登录验证留待后续。

最后一次 HDMI 检查时，盒子在 WinPE 命令行，内核已继续运行。WinDbg 仍在主机独占 COM4。

本轮主机只向独立 Kingston 增加测试文件。板端引导使用临时环境、eMMC 的只读 BL31 装载和 TFTP RAM 写入。原 SanDisk 保持隔离，未执行 eMMC 写入、OTP 操作或 `saveenv`。
