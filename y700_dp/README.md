# Y700 Gen4 外接 DisplayPort

R3.3 已在 TB322FC 长边主 USB-C 口直连一台显示器，确认镜像出图。正反插均完成 HBR3 四通道训练，实际输出为 1920×1080、标称 60 Hz、RGB 8 bpc，优先 CTA-861 VIC 16。扩展桌面、长时间热插拔稳定性和功耗仍待验证。

## TB322FC 直连记录

R2 的 USB-C 直连日志显示主口 UCSI 1、Alt Mode 端口 0、SVID 0xff01、反向插头、四通道 DP。主开关 FSA4480 进入模式 3 返回失败，随后记录 `AUX switch unavailable`。早期日志被 USB 交接重试覆盖，无法据此判断总线应答、芯片版本或后续训练结果。

R3 依照原厂开关时序，先断开、选择方向，等待 50 微秒后再使能，读取控制寄存器并限时检查对应的 SBU 通路。USB 数据线和 AUX 的状态分开判断。依据 [FSA4480 数据手册第 14–17 页](https://www.onsemi.com/pdf/datasheet/fsa4480-d.pdf) 解码开关状态。检查 `Y700 FSA4480 addr` 日志中的 SE5 错误、器件 ID、配置和状态值，`seen` 的第 n 位说明是否读到寄存器 n。未知型号保持禁写。切换成功后还需验证 EDID、物理链路和实际画面。

R3 已在长边主口收到四通道和 HPD 通知。连续五次报 `SE5=ok seen=01 id=f1`，只读了 ID，随后的 `ff` 是未采样的占位值。R3.1 依据 [DIO4480 手册第 13–18 页](https://www.dioo.com/admin/api/upload/img/1702018540920.pdf#page=13) 和本机原厂主口的切换流程，增加 `0xf1` 分支。对两种插头方向设置 `05h=0x18/0x78` 和 `04h=0xf8`，回读配置并核对 `07h` 低六位为 `0x23/0x1c`。拔出时恢复 USB 并分别核实 USB 和 SBU。AUX 切换成功后仍需验证 EDID、训练、第二显示实例及真实画面。

### R3.1 实测与 R3.2 四通道冷启动

R3.1 长边直连，正向插头、四通道、HPD 有效。五次读到 `id=f1 cfg=f8/18 status=ff/23`，其中 `ff` 是未采样的 USB 状态。切换至 AUX 后每次均报 `stage=qmp-up combo-phy-busy`，组合 PHY 的模式和复位寄存器均为 `0x01010101`，SWI 和 override 为零。拔线恢复 USB 读回 `05/00`。AUX 尚未发起事务，无法判断 EDID 和链路训练结果。

R3.2 参考 [Linux QMP combo 控制顺序](https://github.com/torvalds/linux/blob/master/drivers/phy/qualcomm/phy-qcom-qmp-combo.c#L3850-L3925)。[板级检查](Y700PhyPower.h)兼容字节寄存器的低字节读数和四字节重复读数，拒绝全一或不一致的值。

- 仅在有效的四通道 DP 独占请求中处理上述复位状态。USB3 PCS 必须仍在复位、未就绪且未启动，PIPE 时钟必须关闭，DWC3 必须使用 USB2 UTMI。DWC3 在休眠、时钟不可用、复位、交接或无法立即取锁时拒绝提供快照。
- 复核寄存器和连接后才允许切换。保持 USB3 复位，配置方向与 DP 模式，释放 DP 与公共复位，回读六项配置。失败或拔线后恢复原有组合 PHY 设置。两通道模式不走这条路径。
- `Y700 DP: cold-com idle=0` 说明未通过首轮检查。`idle=1` 仍需复查连接与硬件状态。`cold-com-readback` 表示切换后回读失败或连接已变。复测时继续核对 AUX 事务、EDID、训练和真实画面。

### R3.2 实测与 R3.3 显示器兼容性

长边反向插头成功切换 AUX，读到 `status=ff/1c`、`cold-com idle=1`、`usb=0xd` 和 `AUX ready`。两轮连接中每次探测的 AUX 计数均增加 59，累计错误值为 0，随后报 `edid-parse`。尚未进行链路训练。

同一根线把该屏直连 Mac，确认 2560×1440 260 Hz，读到 384 字节 EDID。把同屏数据交给 R3.2 解析器，基础块与 CTA 块通过，第三块返回 `BadExtension`。该 DisplayID 1.2 单节的产品类型为 0，首个 Type I 数据块包含四条时序，声明的载荷中还含 38 字节零填充。三块外层校验和及 DisplayID 内层校验和均正确。

R3.3 在 DisplayID 1.2 单节、首块为 Type I 时允许这种产品类型，在完整子块后识别全零尾部。继续检查长度、校验和、时序、续块和拼接拓扑。同屏数据离线回放得到 8 个候选时序，选择 CTA VIC 16 的 1920×1080 60 Hz。未启用 QHD 或 260 Hz 输出。公开测试仅使用合成数据。

日志 `Y700 DP: blocks=3 edid=0 vic16=1 train=0` 表示读到三块、解析成功、存在 VIC 16 且完成训练。解析和训练字段使用 DpEdid.h 与 DpLinkTrain.h 的枚举值，255 表示未执行。另需核对 `stream=1`、第二显示器发布及实际画面。日志不记录 EDID 原文。

### R3.3 实机结果与 2560×1440 预算

正反插（`cc=0`、`cc=1`）均记录 `phy=8100Mbps x4`、`link=1 stream=1`、`1920x1080@60` 和 `stage=dpu-stream`。实机确认镜像画面可见，内屏上下有黑边，触摸落点偏移。R3.4 的[内屏补偿](../y700_peripherals/README.md#镜像触控与四向键盘)待实机验证。

**链路已达到当前驱动最高训练档，输出仍固定在 1080p60。** 按 [VESA 的 DisplayPort 1.4a 说明](https://vesa.org/displayport-developer/why-displayport/)，HBR3 每通道 8.1 Gbit/s，四通道合计 32.4 Gbit/s，扣除编码开销后有效载荷为 25.92 Gbit/s。两通道时预算减半，不能套用四通道结果。

下表取自同屏 EDID 声明的 QHD 时序，均为**离线计算，尚未在平板上出图**。未压缩 RGB 8 bpc 按含消隐的像素时钟乘 24 bit 计算。[模式预算测试](ModeBudgetTest.h) 使用 HBR3 四通道、810 MHz 链路符号时钟和固定 NVID 32768，MVID 按像素时钟与符号时钟之比取整。

| 刷新率 | 像素时钟（MHz） | RGB8 需求（Gbit/s） | 模型每 64 符号所需有效符号 | MVID |
| ---: | ---: | ---: | ---: | ---: |
| 60 Hz | 241.70 | 5.801 | 15 | 9778 |
| 120 Hz | 486.33 | 11.672 | 29 | 19674 |
| 144 Hz | 580.08 | 13.922 | 35 | 23467 |
| 200 Hz | 805.66 | 19.336 | 48 | 32592 |
| 240 Hz | 972.68 | 23.344 | 58 | 39349 |
| 260 Hz | 1053.73 | 25.290 | 63 | 42628 |

[DpEdid.h](../y700-macos/drivers/soc/dp/DpEdid.h) 和 [DpLinkTrain.h](../y700-macos/drivers/soc/dp/DpLinkTrain.h) 按每个 64 符号传输单元（TU）最多使用 62 个有效符号筛选时序。260 Hz 的需求低于 25.92 Gbit/s，但需要 63 个有效符号，当前模型会拒绝。通过筛选后，[上游补丁](upstream-533.patch) 的 `calcTu` 还会在 32 至 64 之间选取实际 TU 大小，计算有效符号数和发送延迟。要验证 260 Hz，须先核对这些参数、消隐余量与接收端稳定性。也可在确认两端能力后评估 DSC 和 FEC。现有数据不足以断定 260 Hz 必须压缩。

### 提升分辨率和刷新率的实施顺序

1. **先解决帧缓冲。** [DpExt.h](DpExt.h) 给内屏保留到 `0xfde14800`，按 16 KiB 对齐后，`[0xfde18000, 0xff300000)` 共有 20.90625 MiB 可供布局。QHD 每行 10240 字节，32 bpp 单帧占 14.0625 MiB，双帧需 28.125 MiB，缺 7.21875 MiB。上游默认双帧起点 `0xfd6e0000` 会覆盖本机内屏。[prepare.py](prepare.py) 目前要求双帧都映射成功。可先用单帧验证 60 Hz 并检查撕裂，稳定翻页需另行预留内存，或由 [DPU 页表管理代码](../y700-macos/drivers/soc/display/Sm8750Dpu/DpuSmmu.h) 为外屏固定页建立独立的 32 位 IOVA 窗口，验证休眠恢复和释放顺序。
2. **依次验证 60、120、144 Hz。** [Y700Dp.h](Y700Dp.h) 目前限定 1080p、约 60 Hz 和 185 MHz 以内的像素时钟，[Sm8750Dp.cpp](Sm8750Dp.cpp) 只接受默认时序 ID。需让 IOMFB、DP 和 DPU INTF0 使用同一条已验证的 EDID 时序，包括前后肩、同步宽度和极性。模式切换失败时恢复已验证的输出。每档检查显示器报告、INTF0 帧计数、翻页成功与失败次数、内屏闪烁、欠载及功耗。单看链路速率无法判断实际呈现帧率。
3. **再验证 200 Hz 及以上。** [DpExternalModes.h](../y700-macos/drivers/soc/dp/DpExternalModes.h) 参考 Linux 的 675 MHz 像素时钟限制，按每周期两个像素估算。[上游补丁](upstream-533.patch) 的 INTF0 实际配置为每周期一个像素，未启用宽总线或 DSC。200 Hz 起超过此单像素参考值。需验证双像素路径的 DP 和 DPU 配置、水平时序及像素分频。以 200 Hz 为例，双像素路径的目标时钟为 402.83 MHz，链路预算仍按 805.66 MHz 的完整像素率计算。现有证据无法确定本机像素时钟的硬件上限。

## 构建和集成

从本目录执行 `bash test.sh`，会在临时目录派生驱动、运行带 ASan 和 UBSan 的 C++ 测试、编译四个 arm64e 对象并检查跨模块导入。环境使用 Apple Clang 编译 arm64e 内核回调，使用 repro-v4/bin 的 LLVM 18 工具、Python 3、MacOSX 26.5 Kernel.framework 头和 work/driver-inputs/desktop_collection.bin 的 IOMFB ABI。非默认 SDK 可指定 `Y700_SDK`。

- `bash build.sh /absolute/output` 输出三个 Sm8750Dp 对象、一个 Y700ExternalDisplay 对象和两个描述文件。
- `../../bin/python3 -B stage.py /absolute/output /absolute/disposable/native-kexts` 将外屏类加入构建副本的 NativeGopDisplay 包，保留原内屏对象和 Y700 刷新率路径。Sm8750Dp 使用原有胶水对象，需在 KC 的 ErhaiPower 后加入模块。统一构建由 [y700_peripherals/additions.py](../y700_peripherals/additions.py) 和 [build.py](../y700_peripherals/build.py) 调用。
- ErhaiPower 提供 `sm8750_port_events` 及 [ports.cpp](../y700_peripherals/ports.cpp) 的 `y700_dp_acquire`、`y700_dp_current`、`y700_dp_release`。没有强制插入或绕过 FSA 仲裁的启动参数。依赖已注册的 Sm8750Dwc3 和能正常接收 GLINK 通知的 ErhaiPower。

[prepare.py](prepare.py) 从只读 [y700-macos](../y700-macos) 基线 917f84359349d8ea928efa47267408c0a13eea2c 和上游 [PR #533](https://github.com/yzddmr6/onepluspad-2pro-macos/pull/533) 的 33f5e71439701f4a52532082e108d9017124aa32 派生。原 patch 随附，按 SHA-256 校验，只将 drivers/soc 部分应用到临时副本。保留上游版权及 [DP](LICENSE.dp) 和 [GOP](LICENSE.gop) 许可证。板级覆盖独立生成，不修改上游源码、原生内屏对象或启动镜像。

## 板级限制与保护

- 按本机 SKU2 V8 的 DTBO fragment@50 选择主口开关的 DP AUX。仅接受 GLINK 端口 0 的 DP SVID、有效方向、HPD 和匹配的 mux 与 pin。C/E 对应 4 通道，D/F 对应 2 通道。本机长边对应 UCSI 1、GLINK 端口 0。副口不申请 DP。回调只记录状态，训练、断开和 FSA 释放在独立线程执行。
- [Y700PhyPower.h](Y700PhyPower.h) 只复用 [UsbSleep.h](../y700-macos/drivers/soc/usb/Sm8750Dwc3/UsbSleep.h) 的 USB3 参考时钟和 PHY GDSC 唤醒步骤，限时等 CFG_GDSCR。DP 作为 DWC3 电源子设备，关机前先停流并异步确认。共享参考时钟和保留域交 DWC3 在休眠时回收。DP 不写入 USB30、PIPE、QSCRATCH 或 PMIC 电压。通过 [DWC3 适配](../y700_dual/board.py) 的 `y700_dp_usb_config` 只读检查 QSCRATCH。依赖已运行的 MDSS、USB 的 L2D 和 UFS 共用的 L3G 供电，未单独添加 RPMh 投票。DWC3 唤醒是异步的，需验证恢复时序。
- 混合 2 通道保留 USB3 reset 位，4 通道必须独占组合 PHY。独立 USB 3 原型未随本功能启用。若未来并入 Superspeed 路径，必须先完成同一连接代际的 PHY 互斥。
- [DpExt.h](DpExt.h) 核对 E 的 ADT 和控制台，要求 0xfc800000 起的 0x02b00000 字节 splash 保留区，1904×3040、stride 7616、32 bpp。内屏结束地址为 0xfde14800。外屏仅使用 [0xfe328000, 0xfeb11000) 与 [0xfeb14000, 0xff2fd000)，均按 16 KiB 对齐。禁止沿用上游其他机型的物理地址。还需核实实际 DPU SMMU 恒等映射及固件未占用尾部。相机使用托管页和不同 SMMU 窗口，SDHC 走 PIO 和 SDCC2 专用时钟。
- 外屏使用 CTL1、LM4、DMA0、INTF0，启动前检查其他 CTL 占用。仅在 EDID 1.3 或 1.4 宣告驱动支持的 1080p 60/59.94 Hz 时序（含部分缩短消隐时序）、链路训练和 DPU 启流成功后上报热插入。未支持高分辨率、高刷、MST、DSC 或 DP 数字音频。

## 上板验收

1. 先无外屏核对内屏、触控、亮度和相机预览，检查没有虚假第二显示器。插主口前启动日志采集，核对 Sm8750Dp 的 AltMode、Orientation、LaneCount、DPStatus、DPLink 和 Y700ExternalDisplay 的 DPPlugged、ext-flips、ext-flip-failures。
2. 两方向直连 DP 和经扩展坞转 HDMI，分别验证 4 通道与 2 通道，确认扩展与镜像、颜色、动态画面、音频配件互斥、短边口使用和 USB 数据。只有 1440p 且无 VIC 16 或等效 DTD 的显示器应拒绝出图。
3. 连续拔插、HPD IRQ、睡眠和合盖时换线，复核屏幕恢复、SD 卡读写、相机并发和功耗。电源驱动会保存端口 0 的最近一次通知，外显驱动注册后按序号补读。启动电源驱动前就接好的设备仍依赖固件报告，需分别测试带线冷启动与启动后插线。上报状态不能替代显示器实际出图。
