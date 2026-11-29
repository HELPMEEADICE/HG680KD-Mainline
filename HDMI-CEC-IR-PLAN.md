# HG680KD HDMI-CEC 与板载红外验收

基线为提交 `2942ebd` 的原生 HDMI TX 和后续全媒体配置，使用 Linux 7.3.6 内建驱动、双 PP Mali-450 及现有 AIAO、VDP、VDEC、JPGD、VENC 路径。测试日期为 2026-11-29。 [原生 HDMI 基线](HDMI-DRM-ACCEPTANCE.md) · [全媒体基线](logs/539-usb-7.3.6-full.txt)

## HDMI-CEC 寄存器与板级资源

原厂 DTB 将 `hdmi` 标为 **SPI 88 / INTID 120**，将 `hdmi_cec` 标为 **SPI 147 / INTID 179**，两者均为高电平触发。此前的 COM4 探针记录了 3 次 CEC 发送和 3 次 INTID 179 递送。本轮通过 AON 状态分位 W1C 与 GIC pending 回读确认，**本板的 CEC、HPD、RxSense 事件均可递送至 INTID 179**。置 HPD override 后，AON 仅剩 bit 0 时仍为 `pending120=0, pending179=1`，清 bit 0 后 `pending179=0`。驱动保留 SPI 88 资源，并在 INTID 179 处理器内分发 HPD 和 CEC。两条处理路径共享一把锁来更新使能字和确认状态快照。 [原厂 DTS](artifacts/vpu-reverse-factory/out/factory.dts#L1134) · [前次板测](logs/541-hdmi-ram-acceptance.txt) · [本次分位试验](artifacts/arm64-7.3.6-cec-ir/irq-diagnosis-com4.txt) · [HDMI 驱动](src/hi3798mv320-hdmi.c)

早期镜像把 INTID 179 仅当作 CEC 线，模式切换产生的 RxSense bit 1 保持挂起，Linux 记录 `nobody cared` 后屏蔽了该 IRQ。中断诊断中清 CEC bit 10 未释放挂起，单独清 RxSense bit 1 随即释放。本版将 RxSense 留作电平观测，启用 HDMI HPD 和已确认的 CEC TX done、TX fail、RX 三种事件。 [早期镜像及恢复记录](artifacts/arm64-7.3.6-cec-ir/cec-ir-com4.txt)

| 物理窗口 | 字段与语义 |
| --- | --- |
| `0xf8ce4000 / 0x64` HDMI AON | `+0x28[0]` HPD、`[1]` RxSense。`+0x30` 事件使能，`+0x34` 状态及 W1C。HPD/RxSense 用 `[1:0]`，CEC 用 `[13:4]`。 |
| AON CEC 事件 | bit 11 TX 完成，bit 6 失败（原厂 Poll 路径与前测为 NACK），bit 12 RX FIFO 事件。bit 5/7/8/9 与原厂 RX 异常路径有关。普通定向帧 bit 6 在当前实现上报 NACK，仲裁丢失等错误的细分仍需总线注入验证。 |
| `0xf8ce4800 / 0x68` CEC `+0x00/04` | `+0x00` 初值 `0xa08014cc`。历史定向 NACK 后 `+0x04=0x00000102`，暂作为发送诊断字记录。 |
| CEC `+0x08` 控制 | `[30:29]` 清全部/弹当前 RX 条目，`[28:26]` retry limit，`[25:22]` TX operand count，`[21:20]` 原厂 `tx_bfr_ac/tx_auto_calc`，bit 19 手动触发，bit 18 passthrough，`[17:15]` force non-calibration、calibration enable/trigger，bit 14 flush TX FIFO，bit 10 invert broadcast ACK，bit 9 NACK header，`[3:0]` bus owner。 |
| CEC `+0x0c` RX | `[15:12]` 源 LA、`[11:8]` 目的 LA、bit 7 RX 错误、`[5:4]` FIFO 写选择、`[3:0]` operand count。 |
| CEC `+0x1c/20/24` 寻址 | `+0x1c[3:0]` 为 TX initiator。`+0x20[3:0]` 为 destination，bit 4 用于 header-only poll。`+0x24[15:0]` 为地址 capture mask。 |
| CEC `+0x28–34 / +0x38–44` 数据 | TX/RX 各四个 32 位字，首字低字节为 opcode，后接按字节排列的 operands。普通 CEC 帧最多 16 字节（含 header 和 opcode）。 |
| `0xf8000048` AON 时钟 | CEC gate bit 19、reset bit 20，共用 OSC/APB gate 对应 bit 21/22，bus/HDMI reset 对应 bit 23/24。驱动仅修改 CEC 自身的 bit 19/20。 |

AON `+0x20[15:4]` 是原厂 `hdmi_reg_osc_div_cnt_get` 抽取的计数。U-Boot 回读 `+0x20=0x00007cf1`，字段值 `0x7cf`。控制器的 CEC 校准接口位于 `+0x08[17:15]`。驱动沿用固件的 CEC 时基设置，按 CEC core 要求在触发前等待相应的 signal-free time，由硬件执行线上的总线仲裁。现有回读无法确定 AON `OSC_DIV_CNT` 与 CEC 位周期的直接换算关系，CEC pin 13 的上拉、电压、脉宽和接线需要外部示波器或 CEC 分析仪复核。 [U-Boot AON 寄存器](logs/226-hdmi-uboot-registers.txt) · [原厂 HDMI 反汇编](artifacts/arm64-7.3.6-cec-ir/register-disassembly.txt) · [此前 HDMI Pad 查证](HDMI-TX-PLAN.md#41-片内资源原厂-pinmux-和板级证据)

HG680KD 芯片类型 4 的原厂代码将 `0xf800022c/230/234/238[3:0]` 清为 0。原厂 DTB 未给出各 Pad 与插座 pin 13 的逐线对应关系。此版本保留固件的 Pad 设置。 [原厂驱动与 CEC 探针记录](HDMI-TX-PLAN.md#4-hdmi-cec)

## 板载红外寄存器与键表

原厂 DTB 声明 `hivendor,hi-ir`，MMIO 为 `0xf8001000 / 0x1000`，中断 `<0 0x2f 4>` 为 **SPI 47 / INTID 79，电平高触发**，时钟索引为 `0x384`。原厂 `ir_set_clk` 直接修改 `0xf8000048[4]` gate 和 `[5]` reset，启用时置 bit 4、清 bit 5。24 MHz OSC 通过 `IR_CONFIG[6:0]=23` 除至 1 MHz，原厂 ISR 再按 10 µs 单位换算 FIFO 的两个半字。该 DT 节点没有 GPIO 或 pinctrl 属性，原厂驱动经专用接收器的 FIFO 取样。结合板级 DT 和同族实测，按专用 `IR_IN` 路径适配并保留固件复用状态。HG680KD 接收头至 SoC Pad 的走线和 Pad 寄存器仍缺少原理图或电气实测。 [原厂 DT 拓扑](logs/262-wifi-factory-dtbo-topology.txt#L269) · [原厂 IR 反汇编](artifacts/arm64-7.3.6-cec-ir/register-disassembly.txt) · [同族 Hi3798MV300 实作](https://github.com/hataketsu/hi3798mv300-mainline/blob/main/docs/ir.md)

| IR 偏移 | 用途 |
| --- | --- |
| `+0x00` / `+0x1c` | `0x101` 使能接收，`BUSY[0]` 清零后写配置。 |
| `+0x04` | `[31:16]` 最大符号宽度，`[15:14]` 符号格式，`[12:8]` FIFO IRQ 阈值，bit 7 raw mode，`[6:0]` OSC 分频字。当前配置为格式 0、阈值 1、4000 tick（40 ms），保持 10 µs 分辨率。 |
| `+0x20` / `+0x24` | FIFO 数量及数据。格式 0 为低半字低电平 pulse、高半字高电平 space。溢出时先排空 FIFO，再清状态。 |
| `+0x28/2c/30/34` | mask / status / W1C / start。raw RX、超时、溢出状态分别是 `[24:26]`，清除位对应 `[16:18]`。 |

`android_ir_user` 从原厂 vendor 镜像加载 `/vendor/etc/key.xml`。其中 `fiberhome-key` 的常规帧是 NEC 地址 `0x11`，地址和命令都带反码。例如 `KEY_UP` 的原始字 `0xeb14ee11` 按低字节先行解为 `11 ee 14 eb`，对应 Linux scancode `0x1114`。内建表的 38 项都与该组匹配。`0x1154` 对应厂商 `KEY_SEEK`，Linux 7.3.6 输入 UAPI 无同名键，本次省略该项及其它遥控器分组。遥控器实物的地址与按键还需现场对照。 [原厂 XML](artifacts/arm64-7.3.6-cec-ir/stock-key.xml) · [Linux NEC scancode 规则](https://www.kernel.org/doc/html/latest/userspace-api/media/rc/rc-protos.html#nec-rc-proto-nec)

| 按键 | Linux scancode | 输入事件 |
| --- | --- | --- |
| 上 / 下 / 左 / 右 | `0x1114` / `0x1116` / `0x111d` / `0x1111` | `KEY_UP` / `KEY_DOWN` / `KEY_LEFT` / `KEY_RIGHT` |
| 确认 / 返回 / 主页 | `0x1115` / `0x1112` / `0x111e` | `KEY_ENTER` / `KEY_BACK` / `KEY_HOME` |
| 音量加 / 减 / 静音 | `0x114b` / `0x111c` / `0x1147` | `KEY_VOLUMEUP` / `KEY_VOLUMEDOWN` / `KEY_MUTE` |
| 电源 | `0x1143` | `KEY_POWER` |

## 内建驱动与测试镜像

- 原生 HDMI-A connector 与 CEC adapter 通过 notifier 关联。真实 EDID 成功读取后调用 `cec_notifier_set_phys_addr_from_edid()`，EDID 缺失或 HPD 变化时清为 `CEC_PHYS_ADDR_INVALID`。CEC core 提供逻辑地址配置和重试，驱动执行每次 TX、IRQ 通知和 400 ms 的单次硬件超时恢复。RX 读取带头部和长度的帧，经 `cec_received_msg()` 交付。 [HDMI 驱动](src/hi3798mv320-hdmi.c) · [Linux CEC 驱动 API](https://docs.kernel.org/driver-api/media/cec-core.html)
- `hi3798mv320-ir` 复用 hix5hd2 族 raw symbol 模型，使用 MV320 的 `0x101` enable、共享 AON syscon 和专用板级键表。DTS 配置 `linux,rc-map-name = "rc-fiberhome-hg680kd"`，内核使用 NEC decoder，RC/LIRC 提供原始 pulse/space、`EV_KEY` 和键表变更 ABI。 [IR 驱动](src/hi3798mv320-ir.c) · [HG680KD DTS](src/hi3798mv320-fiberhome-hg680kd-arm64.dts)
- 通过 `scripts/remote.ps1` 在 `hedc@ArchLinux-E5-Server:/home/hedc/hg680kd-mainline` 运行 `scripts/build_hdmi_drm_736.sh <上传的项目目录> cec-ir`。构建使用空 `O=` 目录、GCC 14.2.0、`CONFIG_WERROR=y`、`CONFIG_MODULES=n`，编译与 dtc 日志无警告。CEC、RC、LIRC、NEC、evdev 均为内建。RAM 变体关闭 USB Storage、UAS、MMC、MTD。 [构建脚本](scripts/build_hdmi_drm_736.sh) · [配置](artifacts/arm64-7.3.6-cec-ir/kernel.config) · [构建日志](artifacts/arm64-7.3.6-cec-ir/build.log)

## COM4 实机结果

自动验收沿用 COM4 115200 8N1 独占访问和 TFTP 启动流程。CEC/IR 用户态工具在内置 rootfs 的 `/tmp` 中运行。 [CEC/IR 脚本](scripts/cec_ir_ram.py) · [显示与媒体回归脚本](scripts/hdmi_drm_ram.py)

### 镜像与存储边界

| 项目 | 回读结果 |
| --- | --- |
| `boot.img` | 19,789,896 字节，SHA256 `34a3224bba3830022ba16093a60b90145d9913a22b34e2f9d64e679173804ca6` |
| `boot.img` U-Boot RAM CRC32 | `73c844fb`，地址 `0x01fdffc0`，与主机计算一致 |
| BL31 RAM CRC32 | `fa236592`，地址 `0x08020000`，与已验收副本一致 |
| 内核 | `7.3.6-hg680kd-arm64-cec-ir`，服务器构建目录 `out/arm64-7.3.6-cec-ir/clean.MydCuUeX` |

开始时 COM4 连接的是之前运行中的 USB 系统。将其现有挂载切为只读并验证后，重启截停在 U-Boot。BL31 和 `boot.img` 均经 TFTP 装入 RAM 并校验，U-Boot 执行 `bootm 1fdffc0`。验收根为内置 `rootfs`，`/proc/partitions` 无设备条目。测试未向 U 盘 `/boot/boot.img` 或根分区部署或写入任何文件，未刷写 eMMC、访问 OTP 或执行 `saveenv`。临时寄存器诊断只涉及 AON/HDMI 和只读 GIC pending 采样。 [镜像](artifacts/arm64-7.3.6-cec-ir/boot.img) · [SHA256 清单](artifacts/arm64-7.3.6-cec-ir/SHA256SUMS) · [COM4 日志](artifacts/arm64-7.3.6-cec-ir/cec-ir-com4.txt)

### CEC

采集端为 MS2131。`/dev/cec0` 绑定 DRM card 0 的 HDMI-A-1，`cec-ctl --playback` 分配 LA `4`，掩码 `0x0010`，显示 `Playback Device 1`。采集卡真实 EDID 的 CTA HDMI VSDB 与 `cec-ctl` 回读均为 `1.0.0.0`。拓扑扫描只显示本机。 [EDID](artifacts/arm64-7.3.6-cec-ir/edid.bin) · [CEC 命令与寄存器](artifacts/arm64-7.3.6-cec-ir/cec.txt)

| `cec-ctl` 帧 | 目的地址 | 结果 | AON 状态快照 |
| --- | --- | --- | --- |
| `Image View On` `0x04` | `0` TV | NACK ×4，重试用尽 | `0x40` |
| `Active Source` `0x82` | `15` 广播 | `Tx, OK` | `0xc00`，含 TX done bit 11 |
| `Give Device Vendor ID` `0x8c` | `0` TV | NACK ×4，重试用尽 | `0x40` |
| `Give OSD Name` `0x46` | `0` TV | NACK ×4，重试用尽 | `0x40` |

四条帧及拓扑扫描前后 INTID 179 为 `4 → 48 → 48`，末段空闲 3 秒无新增中断。AON mask `0x1841`、pending `0x0`。CEC 最后一次 NACK 的 TX 状态字 `0x102`，RX header `0`，硬件超时计数 `0`。片内 bus-owner 回到 0。接收有效帧、定向 ACK 与物理线电压/波形需要支持 CEC 的对端或外部分析仪。 [CEC 完整记录](artifacts/arm64-7.3.6-cec-ir/cec.txt)

### HPD 与 CEC 物理地址

在 HDMI 线保持接入的条件下，使用 AON `+0x20[1]` override、`[3]` soft value 将内部 HPD 暂时拉低，再恢复 `+0x20=0x00007cf1`。DRM connector 状态 `connected → disconnected → connected`，CEC 物理地址 `1.0.0.0 → f.f.f.f → 1.0.0.0`。INTID 179 `48 → 49 → 56`，包含恢复后的 CEC 配置流量，INTID 120 保持 0。恢复后 AON pending 归零，VDP underflow、fetch underflow、SMMU INTID 181 仍为 0。此测试证实硬件事件到 DRM 和 CEC notifier 的处理路径，插座物理拔插留待现场复验。 [HPD 全程回读](artifacts/arm64-7.3.6-cec-ir/hpd-override.txt) · [寄存器测试程序](artifacts/arm64-7.3.6-cec-ir/hpd-override.c)

### 红外接收

COM4 验证 `/sys/class/rc/rc0`、`/dev/lirc0`、`/dev/input/event0` 均已注册，启动协议为 `[nec] [lirc]`。`ir-keytable` 成功把 `0x1114` 临时改为 `KEY_DOWN`，读回后恢复 `KEY_UP`。媒体回归后用 `ir-keytable -w` 动态加载 TOML，读回的 38 项全部匹配。`IR_ENABLE=0x101`、`IR_CONFIG=0x0fa00097`、`IR_IRQ_STATUS=0`。evdev 报告 repeat delay 500 ms、period 125 ms。 [设备、键表与寄存器日志](artifacts/arm64-7.3.6-cec-ir/ir.txt) · [TOML 键表](artifacts/arm64-7.3.6-cec-ir/fiberhome-hg680kd.toml)

用户确认本轮无法按物理遥控器。`ir-ctl -r`、`ir-keytable -t` 和 `evtest` 分别观察 4 秒，采到 0 个脉冲、0 个 `EV_KEY`，INTID 79 保持 0。空闲采样验证了接口可打开和空闲 IRQ 稳定。实际接收、按键连发、抬起超时和丢键情况留待有遥控器的实机窗口。 [CEC/IR 结果](artifacts/arm64-7.3.6-cec-ir/cec-ir-acceptance.json)

### 显示与媒体回归

在同一 RAM 内核且 CEC 已配置的条件下，通过 MS2131 的接收端寄存器及 UVC 画面和音频采集核对动态切换。五个档位的画面均通过 SMPTE 色条校验，均采到 48 kHz 双声道 1 kHz 测试音，ALSA 各次 288,000 帧，XRUN 为 0。 [模式、画面和音频结果](artifacts/arm64-7.3.6-cec-ir/acceptance.json)

| 次序 | 档位 | VT1 实测 Hz | HDMI ACR CTS | 完整色条帧 |
| --- | --- | ---: | ---: | ---: |
| 1 | 1080p60 RGB8 | 59.999910 | 148500 | 261/261 |
| 2 | 2160p30 RGB8 | 30.000000 | 297000 | 262/262 |
| 3 | 2160p60 YCbCr 4:2:0 8 bpc | 59.999940 | 297000 | 262/262 |
| 4 | 1080p60 RGB8 回切 | 59.999910 | 148500 | 262/262 |
| 5 | 2160p60 YCbCr 4:2:0 8 bpc 回切 | 59.999970 | 297000 | 262/262 |

- AIAO 连续播放覆盖 `2160p60 → 1080p60 → 2160p60`，同一 PCM 流保持打开，48 kHz 共播放 576,000 帧，XRUN 为 0。
- MPV Main10 2160p60 经 V4L2 Request 和 VDP V0 显示 1,080/1,080 帧，60.0 FPS，missed vblanks 和 MSC timestamp mismatch 均为 0，VDEC detile 为 0 ns/frame。
- Lima 双 PP 分别通过 16/16、16/16 个离屏任务，共同通过 32/32 个任务，INTID 126 的增量依次为 32、32、64。JPGD 1080p 消费 1 次 IRQ。VDP 播放器的 Main10 流跑完 1,080 帧并连续输出 48 kHz PCM，VDEC/VDP/AIAO 的 IRQ 增量为 1,080 / 1,094 / 1,800。 [媒体 COM4 日志](artifacts/arm64-7.3.6-cec-ir/board-com4.txt)
- Mesa Lima GLES 60/60 帧通过，INTID 126 增量 180。H.264 1080p60 解码和显示各 1,080 帧，丢帧和 missed vblank 均为 0。MPEG-1、MPEG-2 的 1080p 样本各解码 120 帧，通过参考像素比对。VENC FFmpeg 1080p H.264 编码及 VDEC 回解各 120 帧，各增加 120 次对应 IRQ，VENC SMMU fault 为 0。 [编解码结果](artifacts/arm64-7.3.6-cec-ir/acceptance.json)
- 全部采样点上的 **VDP underflow、fetch underflow、SMMU INTID 181 均为 0**。媒体回归结束后，DMA-BUF 对象与字节均为 0，CMA 已用页回到预热基线 3,217 页，fbcon 恢复为 1080p60。 [最终寄存器与挂载](artifacts/arm64-7.3.6-cec-ir/final.txt) · [fbcon 恢复状态](artifacts/arm64-7.3.6-cec-ir/console-restored.txt)
- 最终复查 HDMI 仍为 `connected`，CEC 为 `1.0.0.0` / Playback Device 1，INTID 179 在 3 秒内保持 57，CEC 发送超时为 0。AON 仅保留已屏蔽的 RxSense bit 1 状态。此时再次核对 IR 键表、存储隔离和 VDP/SMMU 计数。 [回归后 CEC/IR 状态](artifacts/arm64-7.3.6-cec-ir/post-regression.txt)

从项目根目录复跑 COM4 验收的命令如下。第一条命令用 TFTP 引导并完成 CEC、IR 和 HPD override，第二条命令在同一 RAM 内核中执行媒体回归。

```powershell
python scripts/cec_ir_ram.py artifacts/arm64-7.3.6-cec-ir --hpd-override
python scripts/hdmi_drm_ram.py artifacts/arm64-7.3.6-cec-ir --running-ram --release 7.3.6-hg680kd-arm64-cec-ir
```
