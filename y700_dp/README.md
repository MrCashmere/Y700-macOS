# Y700 Gen4 外接 DisplayPort

**2560×1440 240 Hz（2K240）已实机验证。** 机主在一台 TB322FC 上使用 F1.3 DP，经长边 USB-C 直连显示器确认该输出档位。240 Hz 是输出信号刷新率，应用渲染帧率和长期稳定性尚未测量。3840×2160 60 Hz 仅完成离线验证。

R3.3 在同一台平板上正反插均完成 HBR3 四通道训练，确认 1080p60 RGB 8 bpc 镜像出图。F1.3 DP 接屏后曾出现触摸方向错误，手动切为内屏镜像源后恢复。G 版默认[优先以内屏为镜像源](../y700_peripherals/README.md#镜像源与直触)，自动切换还需上机验证。初次连接仍优先 1080p60。

## H 版的两通道共存

长边 D/F 支持[DSC 8 bpp 共存方案](../y700_usb3/coexist/qhd240/dsc8/README.md)。默认仍使用普通 RGB。只有设备能力与精确时序匹配，且 HBR3 ×2 实训成功、DCE2 预约成功，才追加 240 Hz 模式。模式切换会先排空 DP 音频。USB 控制器独立归还，原双口选择逻辑保留。此前四通道 240 Hz 实测不覆盖此路径。

## TurnipMetal 接坞休眠实验

参考 [chenyuhao0628 的接坞 watchdog 记录 #50](https://github.com/chenyuhao0628/legion-y700-gen4-macos/blob/0c58a093b16317806a316ee00e1ce1d38c12a14b/config/pitfall_registry.toml#L618-L627) 和同一提交的补丁 05、06。实验链接在核对原 I 内核后，使用 [dock_sleep.py](../y700_turnipmetal/dock_sleep.py) 重编电源键适配，并向 [build.sh](build.sh) 传入第三个参数 `--dock-sleep`。普通 I 和默认 TurnipMetal 构建均不启用。

- [短按策略](DockPolicy.inc)读取 USB Host 的 `sm8750-usbhost-role`、`Y700HostSleepGuard` 和 DP 的 `Y700DPSleepGuard`。角色为 `host`、USB 控制器仍借出或 DP 仍持有连接时，原本要发出单条系统睡眠请求的电源键短按改走现有的显示器休眠按键路径。保留长按、唤醒和拔坞并成功归还后的原策略。菜单睡眠、自动睡眠、合盖和紧急低电量处理均不在此拦截范围内。属性读取依赖驱动已完成发布。
- UCSI 数据暂时过期时，角色属性可能已失去 `host`，而原双口管理器仍保留上次已确认的主机会话。实验构建在生成的 `Y700Host.cpp` 内、请求 DWC3 释放前开启保护。无论主机启动失败还是正常退出，都等控制器成功归还设备模式后再清除保护。归还失败进入 `held` 时继续保护到重启。准备好本地 `y700_usb3/stock_phy.inc` 后，运行 `bash y700_dp/test.sh --dock-sleep` 可复验[交接与短按保护](test_host_sleep.py)，覆盖状态过期、角色切换、归还失败及反复拔插。
- [内屏电源回调](Sm8750Dp.cpp)只更新状态并通知工作线程。内屏熄灭时，[工作快照](PanelSleep.h)沿用 HPD 低电平的停流流程，保留同一 D/F 扩展坞的 USB 共用通道。实际 HPD、线缆代次和方向仍由端口事件更新。亮屏时用最新端口报告重新训练。停流后，单路也要确认 CTL1 已无活动读取，才能撤销映射。原 QHD 240 Hz、UHD 双路、DSC 及默认复制策略继续生效。
- 电源会话重置可能只清空端口快照，未必发送拔线回调。实验路径在帧缓冲轮询及工作线程内复查快照。熄屏期间仍检查 D/F 共用通道的 FSA 租约，确认失效后等新的端口通知再使用方向和引脚信息。[工作线程回归](test_worker.cpp)由 `bash y700_dp/test.sh --dock-sleep` 运行，接入真实通知分发和 FSA 仲裁逻辑，以模拟的训练结果、USB 占用和扫描状态检查重试与排空顺序。
- 长边端口在两次轮询之间拔出又插回时，[端口仲裁](../y700_peripherals/ports.cpp)在收到断开或音频配件状态时清空旧快照。短边状态变化不影响长边。C/E 直连和 D/F 扩展坞都要收到新的 PAN 通知。即使方向和引脚与上次相同，也要重新确认通道使用权。新通知先于 UCSI 到达时，工作线程等待长边获准使用。等待授权和归还旧 USB 通道期间均不消耗链路训练重试次数。
- [电源工作线程](../y700_turnipmetal/dock_sleep.py)在处理本批消息前完成到期的 UCSI 会话重建，清空旧快照。唤醒重建同时清除旧的重试截止时间。新探测在处理完本批回复后发出，保留本轮先到的 PAN 和未完成的应答。
- 长边 UCSI 已报告 Alt Mode，端口 0 却一直没有有效 DP 高电平时，[补订阅逻辑](../y700_dual/PanReconnect.h)等待至少 1 秒，通常在通道空闲时请求原有的 `0x10` 通知订阅。收到回复或发送被拒后，从通道空闲起再等至少 3 秒，仍缺通知才尝试第二次。每次接入最多补订阅两次。重复低电平不会重置计时。普通 USB、充电连接和 UCSI 隔离期间不发补订阅。
- 如果同方向重插只送达最后一次高电平，工作线程对已有链路读取一次 DPCD 状态。链路健康时保留当前模式，失败才重训。轮询同一快照不会反复访问 AUX。训练结束后再核对端口，避免拔线后仍发布旧显示模式或启动音频。
- 从仓库根目录执行 `python3 -B y700_dual/test_reconnect.py` 可在 ASan/UBSan 下运行[收包、校验和补订阅回放](../y700_dual/test_reconnect.cpp)。32 个共享位置之外，长边初始状态、长边有效高电平、端口 1 和 2 通知、UCSI 传输回复及 UCSI 通知各留一位，PAN 回包留两位。仍按接收顺序处理，超出容量后仍可能丢包。

### PAN 回包缺失时的恢复边界

仅 `--ports` 候选启用这一分支。PAN 的 `0x15` 回包没有事务号。超时、UCSI 重建、拔线和唤醒都不会直接把未收到的回包算作成功。新收到的合法 `0x16` 通知仍会立即发布，C/D/E/F 各引脚均拒绝相互冲突的非零 SVID。

1. 请求入队后至少 1.5 秒未见回包，工作线程通过已有的 `sm8750_adsp_wake()` 唤醒一次本地收发线程，处理可能漏掉中断的 FIFO。不会重启 DSP、复位充电服务或重发旧 ACK。
2. 至少 3 秒仍欠一份回包，同时有真实待应答通知或缺少有效高电平时，请求现有 UCSI 状态机刷新。只有此后新发起的长边 GET_CONNECTOR_STATUS 成功，仍处于 Alt Mode，且无待处理的连接变化，才有 1.5 秒的恢复机会。核对命令、写入计数和时间戳。休眠前的状态、短边回包、旧读请求或错误回复均不放行。
3. 优先按队列顺序应答一条真实通知，否则可使用剩余的补订阅次数。恢复发送给共享发送队列留下三个位置。发送被拒时保留原 ACK 和在途计数，至少再等 3 秒才申请刷新。
4. 同时最多两条未回请求。日志 `Y700 PAN: recovery after fresh UCSI status, two replies outstanding` 表明恢复请求已入队。收到一份回包只减一，不能借迟到回包一次清空两笔。真实通道切换或充电服务代次变化时清理旧接收队列，重复的上线通知不会清队列。

这套策略假设同一传输会话的每个请求至多产生一份回复。固件能否接受第二条请求、是否会重发当前状态、跨会话延迟发送的旧请求会如何回复，均需实机核对。若 UCSI 也不响应，或两份回包都缺失，驱动停止追加 PAN 请求，仍接受真实通知。没有有效的方向、引脚和 HPD 高电平就不启动视频。

运行 `python3 -B -u y700_turnipmetal/lab.py --host-only` 可复验[短按、熄屏和插拔模型](test_dock_sleep.cpp)，以及默认和实验两组[外屏缓冲回收测试](../y700_turnipmetal/test_external.cpp)。实机仍需分别验证纯 USB Host、DP 直连、D/F 接坞时短按熄屏和唤醒、熄屏中拔插及拔坞后系统睡眠。上游记录针对接坞休眠期间的 watchdog 复位，不能推断本机键鼠与触摸短暂停顿已经解决。

## F1.3 DP 如何选择显示模式

1. [解析器适配](prepare.py)读取 EDID 1.3 或 1.4，解析详细时序、支持的 CTA 视频描述符及 DisplayID 时序。[板级筛选](Y700Dp.h)与[链路筛选](../y700-macos/drivers/soc/dp/DpExternalModes.h)只保留显示器声明、当前链路能传输、DPU 能按当前布局扫描的逐行 RGB 8 bpc 时序。相同的完整时序去重，最多发布 16 项。换线、改用扩展坞或改变通道数后，可选项可能变化。 CTA-861 常用逐行时序可对照 [Linux DRM 的 CTA 时序表](https://github.com/torvalds/linux/blob/master/drivers/gpu/drm/drm_edid.c)。
2. 初次连接优先选 CTA VIC 16 的 1920×1080、148.5 MHz 时序，其次选其他 60 Hz、像素时钟不超过 185 MHz 的 1080p 时序。其他候选优先单像素路径，再按与 60 Hz 的差值和较低像素时钟排序。列表超过 16 项时优先保留 1080p60、最高合规 QHD 和 UHD。未声明的时序不会补造。
3. 出图后可在 macOS 的“系统设置”中打开“显示器”，选择外屏提供的分辨率和刷新率。[外屏 IOMFB](external_patch.py)等交换队列、复制任务和待处理帧都空闲才接受布局变更。若返回忙，保留原模式，稍后可重试。接受请求后暂停写入，[DP 工作线程](Sm8750Dp.cpp)重新训练并逐项核对时序 ID、像素时钟、前后肩、同步宽度和极性。切换期间沿用原连接，待确认生效才恢复写入。
4. 如果请求的时序无法启动且仍是同一次连接，工作线程重新按默认规则尝试一次。回退成功后更新模式列表，移除未生效且仍能匹配的失败项，重新连接后再评估。重新连接、模式列表变化或回退时，驱动会更新列表版本号，拒绝使用旧版本号的切换、翻页和帧边界等待请求。回退也失败时不继续报告有效画面。

### 支持范围与离线核验

[DpExt.h](DpExt.h) 和 [Y700Dp.h](Y700Dp.h) 对常规模式要求宽度 640–2560 且为 16 的倍数、高度 480–1440、标称刷新率 24–240 Hz、像素时钟不超过 600 MHz。仅 2560×1440 可将像素时钟上限提高到 1 GHz。额外的 3840×2160 路径限定 24–60 Hz、最高 594 MHz。双像素传输还要求水平消隐和同步宽度为偶数、折半后的时钟为整数 kHz。仅声明 YCbCr 4∶2∶0 的模式不作为 RGB 时序发布。

| 离线场景 | 已核验结果 |
| --- | --- |
| [显示模式回放](ModeMenuTest.h) | HBR3 四通道同屏样例保留 1080p 60/240 Hz 和 1440p 60/120/144/200/240 Hz。两通道保留 1080p60 和 1440p 60/120 Hz |
| [时序和重新训练](UltraModeTest.h) | 4K 24/25/30/48/50/60 Hz、2K 200/240 Hz、Y420 专用时序、重复或过多模式、切档失败恢复 |
| [DP 控制器模拟](test_wide.py) | 实际生成的流配置函数、分频、P0 宽总线开关、MSA 与 TU、两像素切回单像素、错误读回 |
| [DPU 寄存器模拟](output_test.py) | 单路 FHD/QHD、双路 QHD 200/240 Hz 和 4K 24/30/60 Hz、资源冲突、欠载、锁存、超时和断线 |
| [外屏 IOMFB 模拟](test_external.py) | 覆盖忙时重试、拒绝请求、切换确认、回退、过期及无效模式、单双缓冲切换、切换后强制刷新、GPU 完成等待与翻页重试 |
| [复制路径测试](DisplayCopyTest.h) | RGB565 全色回环、4K 整帧和行末边界，配合 [IOMFB 测试](test_external.py) 覆盖缩放、指针叠加与擦除 |

上述结果来自主机测试和 arm64e 编译。显示器接受的信号频率、桌面实际更新帧率和应用渲染帧率需分别测量。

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

正反插（`cc=0`、`cc=1`）均记录 `phy=8100Mbps x4`、`link=1 stream=1`、`1920x1080@60` 和 `stage=dpu-stream`。实机确认镜像画面可见，内屏上下有黑边，触摸落点偏移。F1.3 DP 实测内屏为源时触摸恢复，G 版默认[优先以内屏为镜像源](../y700_peripherals/README.md#镜像源与直触)。

**R3.3 的链路已达到驱动最高训练档，当时输出仍固定在 1080p60。** 按 [VESA 的 DisplayPort 1.4a 说明](https://vesa.org/displayport-developer/why-displayport/)，HBR3 每通道 8.1 Gbit/s，四通道合计 32.4 Gbit/s，扣除编码开销后有效载荷为 25.92 Gbit/s。两通道时预算减半，不能套用四通道结果。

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

### 帧缓冲与刷新保护

- [DpExt.h](DpExt.h) 沿用板上外屏 A、B 起点。映射区间为 `[0xfe328000, 0xff300000)`，共 16,613,376 字节。QHD 及以下使用每像素 4 字节，4K 使用每像素 2 字节。
- 宽高均不超过 1920×1080 的合规模式可使用 A、B 双缓冲。只有当前生效的模式和列表版本号都匹配才允许翻页。连续三次翻页超时后退回当前前台页复制。更大模式只从 A 开始扫描，禁止翻页到 B。QHD 行长 10240 字节，单帧 14.0625 MiB，会占用原 B 页的一部分。双帧需 28.125 MiB，即使用完内屏之后的保留区也还差 7.21875 MiB。
- [DPU 输出适配](output_patch.py)检查 CTL1 提交、INTF0 启用和帧计数推进。停流超时会保留旧布局，阻止复用尚未释放的缓冲区。较大模式在帧边界附近开始复制，默认提前 700 微秒，等待有时限，超时仍可复制。单缓冲仍可能撕裂或丢帧。
- [复制优化](DisplayCopy.h)只对同尺寸、无缩放、无需混合光标的 BGRA 行直接复制。较大模式的单缓冲路径默认允许局部更新，要求 GPU 栅栏已确认、内容连续、脏区有效、没有缩放或光标变化。保留周期性整帧更新和抽样复核，发现不一致时立即重绘并停用局部更新。G7 的用户态 Metal 渲染与外屏内核复制是两条独立路径。
- 切档后即使桌面静止，也会请求刷新完整画面。该次刷新仍须等待 GPU 完成，翻页或等待垂直消隐暂时失败时保留重试请求，不开启定时强制刷新。

### 双像素输出、4K 双 mixer 和内存布局

- [时钟与传输](wide_patch.py) 参考 Linux 的 [DP 控制器](https://codebrowser.dev/linux/linux/drivers/gpu/drm/msm/dp/dp_ctrl.c.html#2464)、[P0 宽总线设置](https://codebrowser.dev/linux/linux/drivers/gpu/drm/msm/dp/dp_panel.c.html#594)及[水平时序折算](https://codebrowser.dev/linux/linux/drivers/gpu/drm/msm/disp/dpu1/dpu_encoder_phys_vid.c.html#105)。I 基线保留原有 4K 2ppc 路径；TurnipMetal 03 的 `external.py` 在临时构建树中覆盖 `DpExt.h`、`SplitPlan.h` 和输出策略，使 QHD 200/240 Hz 使用 2ppc（内部像素时钟 402.83/486.34 MHz），4K 24–60 Hz 与上游真机验证路径一致，使用 1ppc 加双 mixer，CTA 4K60 为 594 MHz，4K60 缩减消隐为 533.25 MHz；`DATABUS_WIDEN` 只在超过 600 MHz 的模式启用。MSA 和传输预算仍按完整像素时钟核算，TU 沿用整数填充。未实现 DSC 和 FEC，260 Hz 样例未开放。

- [DPU 路由](output_patch.py) 依据 [SM8750 DPU 资源表](https://github.com/torvalds/linux/blob/master/drivers/gpu/drm/msm/disp/dpu1/catalog/dpu_12_0_sm8750.h) 配置 DMA0/1、LM4/5、PP4/5，经 MERGE_3D_2 合至 INTF0。双路使用相同帧基址与整帧行长，左右各取半幅。TurnipMetal 覆盖层让 `INTF_CFG2` 的宽总线位只跟随 2ppc，4K 的 1ppc 双 mixer 保持关闭；I 基线文件不改动。检查占用、关键寄存器读回、CTL 提交、帧号前进和欠载。冲突或启动失败时拒绝该档并尝试默认模式。

- [4K 单缓冲](DisplayCopy.h) 将桌面合成结果转换为 RGB565。行长 7,680 字节，单帧 16,588,800 字节，映射内剩余 24,576 字节。DP 线缆仍发送 RGB 8 bpc，但渐变可能出现色带。单缓冲可能撕裂，切换格式时可能短暂看到旧帧。没有扩展物理地址范围。另保留[双 32 位帧缓冲容量模拟](SplitPlanTest.h)，仅用于主机测试。

## 构建和集成

从本目录执行 `bash test.sh`，会在临时目录派生驱动、运行带 ASan 和 UBSan 的 C++ 测试、编译四个 arm64e 对象并检查跨模块导入。环境使用 Apple Clang 编译 arm64e 内核回调，使用 repro-v4/bin 的 LLVM 18 工具、Python 3、MacOSX 26.5 Kernel.framework 头和 work/driver-inputs/desktop_collection.bin 的 IOMFB ABI。非默认 SDK 可指定 `Y700_SDK`。

- `bash build.sh /absolute/output` 输出三个 Sm8750Dp 对象、一个 Y700ExternalDisplay 对象和两个描述文件。
- `../../bin/python3 -B stage.py /absolute/output /absolute/disposable/native-kexts` 将外屏类加入构建副本的 NativeGopDisplay 包，保留原内屏对象和 Y700 刷新率路径。Sm8750Dp 使用原有胶水对象，需在 KC 的 ErhaiPower 后加入模块。统一构建由 [y700_peripherals/additions.py](../y700_peripherals/additions.py) 和 [build.py](../y700_peripherals/build.py) 调用。
- ErhaiPower 提供 `sm8750_port_events` 及 [ports.cpp](../y700_peripherals/ports.cpp) 的 `y700_dp_acquire`、`y700_dp_current`、`y700_dp_release`。没有强制插入或绕过 FSA 仲裁的启动参数。依赖已注册的 Sm8750Dwc3 和能正常接收 GLINK 通知的 ErhaiPower。

[prepare.py](prepare.py) 从只读 [y700-macos](../y700-macos) 基线 917f84359349d8ea928efa47267408c0a13eea2c 和上游 [PR #533](https://github.com/yzddmr6/onepluspad-2pro-macos/pull/533) 的 33f5e71439701f4a52532082e108d9017124aa32 派生。原 patch 随附，按 SHA-256 校验，只将 drivers/soc 部分应用到临时副本。保留上游版权及 [DP](LICENSE.dp) 和 [GOP](LICENSE.gop) 许可证。板级覆盖独立生成，不修改上游源码、原生内屏对象或启动镜像。

## 板级限制与保护

- 按本机 SKU2 V8 的 DTBO fragment@50 选择主口开关的 DP AUX。仅接受 GLINK 端口 0 的 DP SVID、有效方向、HPD 和匹配的 mux 与 pin。C/E 对应 4 通道，D/F 对应 2 通道。本机长边对应 UCSI 1、GLINK 端口 0。副口不申请 DP。回调只记录状态，训练、断开和 FSA 释放在独立线程执行。
- [Y700PhyPower.h](Y700PhyPower.h) 只复用 [UsbSleep.h](../y700-macos/drivers/soc/usb/Sm8750Dwc3/UsbSleep.h) 的 USB3 参考时钟和 PHY GDSC 唤醒步骤，限时等 CFG_GDSCR。DP 作为 DWC3 电源子设备，关机前先停流并异步确认。共享参考时钟和保留域交 DWC3 在休眠时回收。DP 不写入 USB30、PIPE、QSCRATCH 或 PMIC 电压。通过 [DWC3 适配](../y700_dual/board.py) 的 `y700_dp_usb_config` 只读检查 QSCRATCH。依赖已运行的 MDSS、USB 的 L2D 和 UFS 共用的 L3G 供电，未单独添加 RPMh 投票。DWC3 唤醒是异步的，需验证恢复时序。
- 四通道独占组合 PHY。混合两通道由 [LiveDock](LiveDock.h) 控制 COM，USB 归还 PCS 后才恢复共享时钟。
- [DpExt.h](DpExt.h) 核对 E 的 ADT 和控制台，要求 0xfc800000 起的 0x02b00000 字节 splash 保留区，1904×3040、stride 7616、32 bpp。内屏结束地址为 0xfde14800。外屏 A、B 起点分别为 `0xfe328000`、`0xfeb14000`，均按 16 KiB 对齐。映射和单帧占用见上文。禁止沿用上游其他机型的物理地址。还需核实实际 DPU SMMU 恒等映射及固件未占用尾部。相机使用托管页和不同 SMMU 窗口，SDHC 走 PIO 和 SDCC2 专用时钟。
- 外屏通过 CTL1 和 INTF0，单路使用 DMA0 和 LM4，双路增用 DMA1 和 LM5。只支持一条 SST 输出，不支持多屏拼接、MST、DSC 和 DP 音频。

## 上板验收

1. 先无外屏核对内屏、触控、亮度和相机预览，检查没有虚假第二显示器。插主口前启动日志采集，核对 Sm8750Dp 的 AltMode、Orientation、LaneCount、DPStatus、DPLink 和 Y700ExternalDisplay 的 DPPlugged、ext-flips、ext-flip-failures。
2. 两方向直连 DP 和经扩展坞转 HDMI，分别验证 4 通道与 2 通道，确认扩展与镜像、颜色、动态画面、音频配件互斥、短边口使用和 USB 数据。检查只有 1440p 合规时序的显示器能否启动，只有超出范围时序的显示器应保持离线。
3. 查看「更多 → DP 镜像触控」顶部的当前信号、协商链路和帧缓冲格式，分别与显示器信息页及 `Y700DPOutput` 核对。按菜单实际提供的档位依次验证 1440p 60、120、144、200、240 Hz 或 4K 30/60 Hz，再切回 1080p。检查画面中缝、色阶、鼠标、撕裂和内屏触控。若无信号，拔屏后从低档重新验证。
4. 连续拔插、HPD IRQ、睡眠和合盖时换线，复核屏幕恢复、SD 卡读写、相机并发和功耗。电源驱动会保存端口 0 的最近一次通知，外显驱动注册后按序号补读。启动电源驱动前就接好的设备仍依赖固件报告，需分别测试带线冷启动与启动后插线。上报状态不能替代显示器实际出图。
