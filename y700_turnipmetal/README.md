# TB322FC 的 TurnipMetal 合并实验

[项目源码版本](../VERSION)及默认源码图形栈为 [1.2.0 / TM120](v120/README.zh-CN.md)，旧板级镜像/包匹配版本为 [v0.17.1](../CANDIDATE_VERSION)。手工流程使用的历史输入基线为 [Y700 I v0.14.9](https://github.com/MrCashmere/Y700-macOS/commit/5ec89c0fac51f32ab9265ff08a7682025e01b318)，图形栈固定到[一加 v0.15.0 预览版](https://github.com/yzddmr6/onepluspad-2pro-macos/releases/tag/v0.15.0) 的 [c5dee36](https://github.com/yzddmr6/onepluspad-2pro-macos/tree/c5dee36fa8637bc6b558168fc0609f5ae8750547)。

**内屏刷新率**　TB322FC 可在两路 `COUNT_EN` 同时读零时继续扫描。切档入口按 `DpuSlices.h` 的计数采样规则，在现有 50 ms 上限内确认两侧扫描行变化、帧各推进至少两次且差值不超过一帧。两路使能读数必须在事务内保持一致。带宽申请后的安全窗口和锁存后的双路时序回读仍须通过。该检查不改写计数使能寄存器。

**v0.17.1**保留 26C62、原 GPU 帧等待及既有的驱动签名和缓存校验。新[编译器配对验证](metal_candidate/README.md)和[调度模型](scheduler/README.md)独立运行。默认安装流程没有改用它们。外屏 L3 分配与内屏表分开，失败时不向外屏发布无效映射。主机回放不能证明实机性能、应用兼容性、色彩或插拔表现。

**TurnipMetal 02 曾在 TB322FC 上进入桌面，机主确认内屏画面和触摸正常。** TurnipMetal 02 已记录内屏首个 UBWC 压缩帧。DP 720p、1080p、QHD 和 UHD 的压缩路径目前只通过主机模拟，QHD / UHD 直扫默认关闭。历史本地构建参数仍进入原有流程，脚本不连接平板，显式指定 `--boot` 才生成本地候选文件。主线打包仍要求原来的 NativeAdrenoMetal。[仅用公开源码复验](#仅用公开源码复验) · [本地构建和回读](#本地构建和回读启动候选文件) · [来源与许可](#来源与许可)

**深睡、充电与机内更新**　[PowerKit 候选和验证步骤](../y700_powerkit/README.md) 使用独立的 `--powerkit` 入口，提供 safe、charge、panel 和 full 四种配置。完成离线回读后仍需实机验收。原来的 `--ports` 继续用于单独的外设试链接。

**外设离线候选**　[五项移植和复验记录](PORTS.md)涵盖 UFS、相机、触控 DMA、DP 接坞休眠和只读充电遥测。仅在加上 `--ports` 时接入临时构建。下文的实机记录均来自原版。

## TurnipMetal 03

[第六轮核查与镜像摘要](RECOVERY-03.md#第六轮复验) · [第五轮恢复测试（528b914）](RECOVERY-03.md#第五轮复验) · [第四轮恢复测试（5acf9e8）](RECOVERY-03.md#第四轮复验) · [第三轮恢复测试（01fad44）](RECOVERY-03.md#第三轮复验) · [第二轮恢复测试（bf876fc）](RECOVERY-03.md#第二轮复验) · [首轮故障核查（ff12e92）](AUDIT-03.md) · [首版 03 验收记录（51f245e）](VALIDATION-03.md)

本版基于 PowerKit 05 提交 `a6a9498`，上游固定在 v0.15.0 的 `c5dee36`。先校验 I 的内核和 Project，再在临时目录替换组件。不带参数的 [lab.py](lab.py) 只显示主线 TM120 源码帮助，历史 TM100 入口为 `--tm100`；进入历史 03 路径仍显式传 `--tm03`，旧的独立 `--host-only` 仍保留 02 回归路径。[从空目录构建](../y700_build/README.md) 的 `pipeline.py` 默认选 03。

| 项目 | 实现与检查 |
| --- | --- |
| P0 编码同步 | [tm03.py](tm03.py) 在读取 IOSurface 前分段等待 GPU，每次最多 20 ms，总预算 900 ms。停止会话、等待失败或加锁失败时归还 RAW 槽，解锁或内存收尾失败时放弃提交。会话模型覆盖 AVC、HEVC 8/10 位、分片、忙碌回退、非本任务表面和等待失败。 |
| P1 DRAM 带宽 | CPU 两簇由[重编的温控模块](thermal.py)投票。原 v0.15.0 对象用于核对导出及调度回调 ABI。内屏与 DP 共用一个显示客户端，按全宽、垂直总行数、刷新率、每像素 4 字节与 20% 余量相加。DSC 不减计显存流量。写时序前申请失败会回滚两屏合计值，锁存未确认时保留较高值。DP 单路和双路都要确认停流才释放映射和带宽。PowerKit 在内屏双路停稳后撤销内屏申请，冷恢复前重新申请。连续两次失败时，仍会尝试恢复共享电源域 MMCX 的请求，内屏保持暂停。唤醒和休眠回滚都检查已启用的帧计数器是否前进，允许正常回绕。 |
| P1 解码分配 | NV12 / P010 使用整页分配的 `IOSurfaceAllocSize`，保留原有复制回退。整帧和分片写入都检查加锁及解锁结果，零拷贝帧仅在 VPU 释放和写锁解除均成功后交付。854 × 480 样例的有效布局为 645,120 字节，分配为 647,168 字节。 |
| P2 内屏截图 | [shot.py](shot.py) 校验 1904 × 3040 的实际显示槽、标志区地址、平面、偏移和映射长度。持有 IOSurface 使用计数及窗口引用。只读接口仅允许 root，压缩帧导出 98,304 字节元数据和 23,347,200 字节像素块。压缩帧读回前后检查翻转和暂停状态，读到一半发生切换时丢弃结果。独立的 arm64 工具通过 Metal 解压并生成 PNG。 |

03 在临时目录用固定的 v0.15.0 源码、[elden 板表和补丁 05](../y700_ci/baseline.toml) 的温控参数重编。CPU/GPU 被动阈值均为 85 °C，XO 为 52/56 °C，TSENS 临界值保留 125 °C。两个 USB 温度通道分别为 Gen4 0x747 和 Gen3 0x147。构建和回读检查同一编译单元内的板级参数，只有原始五份镜像按对应配置的完整摘要走历史检查。这些数值是配置，尚无实机温度数据。[调度接口](ThermalAbi.h)按 [XNU 固定版本](../y700-macos/pins/kernel.lock.toml) 核对。原有 Thermistor.h 表保留 GPL-2.0-only 标识。

热控参数 `kern.erhai_cpu.thermal_smooth` 默认为 1。同一轮的传感器共用冷却状态快照，0 恢复旧的逐传感器步进。切换后，尚有冷却请求的温区仍接受有效样本。硬件限幅和内核共享状态使用原始等级。系统通知单独过滤，轻度升温持续 3 秒后发布，XO 过阈或速度上限不高于 85% 时为 1 秒，降级等待 5 秒。严重和临界升级立即发布。

同一 `kern.erhai_cpu` 下，`interactive_floor_mode` 默认为 1，仅对 UI、Above UI、实时及用户发起类任务启用交互下限。0 关闭，2 恢复原任务类别范围。`up_rate_limit_us` 和 `down_rate_limit_us` 可设为 0–50000 微秒，默认分别为 0 和 1000。升频和活动时降频均受硬件最小间隔约束，0 表示只用硬件间隔。切换到全域空闲时可按硬件间隔降频，等待域锁后重新核对负载与输入加速。量子回调只尝试升频。外层策略仍写两簇上限，由温控轮询与低电量和温度限制一起裁剪。临界保护和超出热控或策略上限的降档沿用紧急处理。

03 两个显示实例在刷新时只查询 GPU 状态，提交新帧时的等待上限为 2 秒。回读直接检查内核集合内各模块的代码段，确认编码等待、CPU 与显示带宽调用均指向配套 GPU 模块。四档构建还会对比内核、Project、Data 种子与信任缓存，核对本机重建的 OTA 工具和截图工具。外屏保留原来的复制、直扫开关、DSC、音频和断连处理。DP 翻帧后核对输出路由、图像和光标配置，未确认前保留新旧两帧。直扫映射释放超时会在复用前重试。复制缓冲区初始化失败时，只有原分辨率、原路由且同步成功才会重新映射。PowerKit 在睡前两路内屏均已关闭时也会复核空闲状态。

02 和 03 共用[启动头转换与参数校验](boot_policy.py)。试链接及回读分别检查 GPU 和主内核中的参数标记。[主机测试](test_gpu_boot.py)用模拟的 `PE_parse_boot_argn` 调用固定上游的参数读取代码。v0.15 使用 `sm8750-gpu-idle-ms`，默认空闲 4000 毫秒后进入 slumber。原 I 的 `sm8750-gpu-cohtest` 开关已移除，V9b 和 V9c 在启动自检阶段固定执行。自检晚于可选的 GPU LLCC 配置。现有 `sm8750-llcc-island-live=1` 用于休眠判断，不能证明 GPU 缓存配置早于 ADSP 启动。保留 GPU LLCC 和 IFPC 的原默认值，未启用旧版空闲、DDR 或并行锁页参数。

内屏切换刷新率前会在带宽请求返回后再次检查双路扫描位置。写入后，两路帧计数均向前推进且时序匹配才会报告新刷新率。内屏 UBWC 状态读回全 1 时保留当前帧，下一次读回确认错误后才回退。

03 内屏会提前归还合并时被新光标替代、复制线程尚未取走的纯光标请求。已取走的帧、混合底图和没有独立绘制任务的请求仍按原顺序完成。轮询生产者、等待切回启动帧、暂停显示或停止复制时不提前归还。主机模型用四个光标表面分别模拟提交与显示时钟，并核对每条请求的完成、围栏和引用次数。

03 的全帧交换如果也提交了可见光标，即使光标地址与位置相同，也会用 `ShowDirty` 请求刷新像素。仅重显相同底图时仍按原规则处理。底图与光标一起变更时共用一次 FLUSH。操作值 3 仅用于同步的 V5 驱动调用，状态栏沿用原有的显示、隐藏和锁存统计。

外接 DP 停流时，旧 CTL1 提交清零后再关闭 INTF0。清除已发出但尚未确认时，保留当前页、待切页、映射和时钟，后续清理只检查原请求。寄存器确认停稳后，两个直扫槽和复制池按顺序退出。某一槽退出失败会阻止重新开流。清理沿用工作线程的 25 毫秒唤醒，不消耗链路训练次数。如果硬件一直不确认，外屏和相关电源应答会保持等待，仍需实机验证。03 在写 DPU 编码器之前申请带宽，结算后再检查连接与资源占用。

### 抓取内屏

`--powerkit all` 在输出的 `tools/` 中提供 `gop-shot`。基础版可在开发机单独构建工具，输出到新目录。

```sh
python3 -B y700_turnipmetal/lab.py --tm03 --tools ../turnip-build/TB322FC-TM03-tools
```

把工具复制到已运行 03 的平板。在目标机上用 `sudo ./gop-shot panel.png` 写入新的本地文件。工具会检查显示布局和 Metal 纹理大小，尺寸不符、命令执行失败或表面繁忙时拒绝生成压缩帧截图。不要上传含私人信息的画面。此接口只读取内屏基础图层，未合成硬件光标或 DP 独立桌面。

### 03 实机待验

优先检查内屏、触摸、录屏及 AVC / HEVC 导出，再验证 854 × 480 和高分辨率解码、刷新率切换、接坞与休眠恢复。对比压缩和线性画面的颜色、方向与边界，记录带宽、欠载、掉帧和实际功耗。下节实机记录只适用于 02。

## 首次实机启动

本次在一台 TB322FC 16 GB / 512 GB 上由 H 升级。系统沿用 I v0.14.9 板级标识。原厂 GPU 固件加载成功，Adreno 830 启动成功，日志出现 `TurnipMetalDevice`。

| 检查 | 本次记录 |
| --- | --- |
| GPU 内存 | 驱动报告额度 11,264 MiB，其中给窗口服务预留 1,536 MiB。实际占用峰值仍需测量。 |
| 内屏 | VIG0/1 就绪，首次确认压缩翻转为 1904 × 3040，像素行距 7680 字节，标志区行距 128 字节。 |
| 桌面 | 内核启动后第 42 秒启动 WindowServer。第 71、86 秒的采样中，WindowServer、loginwindow、Dock、Finder 和 SystemUIServer 均在运行。 |
| 异常 | 至约 133 秒的采样中未见 WindowServer 崩溃、GPU 页故障、挂起或恢复。 |

此次只验收内屏首次启动和基本触摸。四档切换、持续渲染帧率、睡眠唤醒、外屏和外设仍需逐项实测。

## 已合并的部分

- 02 和 03 保留 I 版的视频固件。试链接和 BOOT 回读都会按板表和固件清单核对视频驱动与 Project 中的实际文件，检查完整路径、文件长度和整文件 SHA-256。视频驱动的 `__TEXT` 段应有两个独立的 `yvv` 参数标记。视频级别仍为 6。换用其他固件需要单独核对来源、驱动与安装目录，不能只改文件名。
- 03 在 I 版核对之后重编视频核心。首次打开视频时，若固件文件、摘要、格式或元数据在 PAS 启动前出错，且没有看门狗、SMMU 故障或已有 PAS 状态，驱动先尝试撤销映射、下电并释放 DMA，再隔离核心。清理失败会保留隔离原因和未确认的资源。编码和解码都不复用隔离中的会话。主机模型覆盖这些失败及并发查询，未验证实际硬解或睡眠。
- 新 03 内核回读会比对视频模块里的 `v3fail` 函数，排除链接器填写的指令位置。单独使用 `--verify` 时需用相同工具链重编这个对象。清单中按完整摘要核准的五份历史镜像保留原核心。两种路径都核对固件和参数标记。
- [lab.py](lab.py) 核对发布清单和两个压缩包的哈希，整包替换旧插件及其 Vulkan 库，保留新插件配套的编译器、缓存标识和签名。更新 Y700 原有路径下的探针，确认固件加载器相同。新旧 Project 文件树逐文件比较。
- 先复现 E 和 I 内核，再按 v0.15.0 清单接入 GPU 模块。[board_firmware.py](board_firmware.py) 复用 I 版两份完整的 VendorFirmware.o，检查 ZAP 摘要字段之外的字节与上游一致。核对 GMU、SQE、AQE 与联想 ZAP 的长度和摘要，驱动仍执行原有加载校验。保留联想板级电源、DPU、面板、DP 输出、USB、音频、相机等实现。旧 GPU 的稀疏空闲调度未移植到新版。
- [refresh.py](refresh.py) 移植当前档位优先和失败重试逻辑，继续使用 I 版字段布局、内屏事务锁及 Display I3 空闲策略。切换时检查 CTL0 锁存、帧计数、两路 INTF 的水平与垂直时序以及两路 DSI 总量。未经确认的切换不更新上报档位，再次请求旧档位也会重试。内屏通过 [0x41 模式块](ModeBlock.inc)返回最近确认的颜色和 Timing ID。查询复用刷新对象的时序表，其他块沿用 IOMFB 接口，外屏实现保持独立。[test_modes.cpp](test_modes.cpp) 运行 16 种档位组合、96 个失败恢复场景，以及重复缺少同步沿、右路水平时序异常和时序列表分配失败测试。
- [display.py](display.py) 在临时目录重建内屏及外屏显示驱动。内屏通过源码调用原有 60、90、120、165 Hz 切换和光标统计，编译时校验 I 版的字段布局。两个显示实例都在复制线程用 [GpuFrame](https://github.com/yzddmr6/onepluspad-2pro-macos/blob/c5dee36fa8637bc6b558168fc0609f5ae8750547/drivers/soc/gpu/GpuFrame.h) 等待当前底图及叠加层，超时、无服务或压缩布局不支持时跳过帧。回退到上一帧时再次检查该帧。
- [Frame.h](Frame.h) 与上游 Metal 端共用 [SurfacePixels.h](https://github.com/yzddmr6/onepluspad-2pro-macos/blob/c5dee36fa8637bc6b558168fc0609f5ae8750547/drivers/common/include/SurfacePixels.h)。同一像素格式可能有两种布局。以 1904 × 3040、单平面 AGX、偏移 0 为例，紧凑线性像素占 23,152,640 字节。当分配量达到 23,445,504 字节，生产者可能改用 UBWC。这是构造样本，还没有本机 WindowServer 的分配记录。

## 内屏

[panel.py](panel.py) 从 I 版重编 DpuFlip，将上游 [DpuUbwc.h](https://github.com/yzddmr6/onepluspad-2pro-macos/blob/c5dee36fa8637bc6b558168fc0609f5ae8750547/drivers/soc/display/Sm8750Dpu/DpuUbwc.h) 的配置与 Y700 双路扫描结合。要求 CTL0、VIG0 和 VIG1 各在正确位置，两路各输出 952 × 3040，输出横坐标分别为 0 和 952。原生 UBWC 的两路共用标志区及像素区起点，行距分别为 128 和 7680 字节，标志区共 98,304 字节。保留原有 DMA4 光标、刷新率、SMMU 生命周期和空闲统计。

**TM03 较大文字模式**　[双 VIG 缩放与回归说明](PANEL-SCALE.md)。1524 × 2432 的全屏帧通过检查后，由两路 QSEED4 同步放大并在同一帧锁存，避免连续改写正在扫描的启动缓冲。合入光标队列后的组合已通过主机模型与候选回读，实际出光仍需同机对照。

压缩直扫只接受 GPU 已完成、无裁切的单平面 AGX `&BGA`，沿用 `yf` 和 `yl` 开关。V5 请求使用私有格式标识，旧消费者会拒绝。解码出错后，在下次请求或巡检时回到启动帧并停用压缩翻转，线性路径仍可用。压缩画面不交给 CPU 行读取和线性截图。用 [test_panel.cpp](test_panel.cpp) 驱动重编后的翻转引擎，检查寄存器、映射边界、拒绝路径、延迟生效和解码故障。

## DP 外屏

TM03 接入 PowerKit 或 `--ports` 时，[接坞保护](DockIdle.inc)由 ErhaiPower 原有的工作线程申请系统空闲睡眠断言。USB 主机角色、借出的 xHCI、DP 接坞任一仍在用就保持保护。拔坞后要等控制器归还、外屏停流和租约释放，并复核最新端口快照。通知遗漏或请求失败由原有工作周期复核。纯充电不占用这项保护。

短按电源键仍由 [DockSleep.h](../y700_dp/DockSleep.h) 决定是否只关闭显示。空闲断言不拦手动系统睡眠。收到系统关停请求后，外屏仍须完成停流和电源应答。主机测试只模拟断言的异步队列，未验证临界时刻插拔、xHCI 在主动休眠时的行为和实际唤醒。

同一线程用 [Y700DataRoute](UsbRoute.h) 发布最近确认的 USB 数据口。C1 为长边，C2 为短边 USB 2.0。低两位给出选口，0 表示没有确认的数据口。原因取自 [UCSI 的实际提交](UsbDecision.inc)，区分电脑端、外设、复核后外设优先、纯 PD、无数据、检查中、过期、选口失败和未知。另两位分别记录最近上报的主机角色与 xHCI 借用，角色消失时借用可能尚未归还。它们与供电口 `Y700InputPort` 分开。

原始样本的单调时戳保留 15 秒有效期。通知和另一端 ACK 不续期。检查中、通道失效或过期时隐藏数据口，保留占用信息。此属性只读，可能落后于热插拔，不保证实时电平、枚举成功或协商速率。运行 `python3 -Bu y700_turnipmetal/test_usb_route.py` 对比新旧线级轨迹。GPIO29、角色切换和充电授权仍归原有驱动管理。

上述两种接坞构建还会[重编 QRTR](dock_domain.py)。DSP 线程在原有路由锁内将充电域状态和上线次数写进同一个 64 位原子值。现有查询接口一次读出两者，避免重连时将新状态配给旧连接。传输丢失通知仍走原有路径。运行 `python3 -Bu y700_turnipmetal/test_dock_domain.py` 验证更新交错、重复通知和计数回绕。

| 输入 | 实验路径 | 主机验证范围 |
| --- | --- | --- |
| 1904 × 3040 内屏 UBWC | VIG0、VIG1 共用 IOSurface 映射，DMA4 光标 | 双路地址、横跨分界线的光标、故障回退 |
| 双缓冲 DP，最大 1920 × 1080，UBWC | DMA0 读取压缩副本，DMA1 显示光标 | 1280 × 720、1920 × 1080 |
| DP 2560 × 1440，UBWC | 单路 DMA0 或双路 DMA0/1，线性 BGRA 回退 | 单路、双路、240 Hz DSC 链路配置 |
| DP 3840 × 2160，UBWC | 双路 DMA0/1，线性 RGB565 回退 | 分屏地址和步幅、DMA2 光标、右路解码故障 |

[external.py](external.py) 仅修改临时目录内的外屏驱动。[ExtPresent.inc](ExtPresent.inc) 在 GPU 完成后检查映射范围。[Dma.inc](Dma.inc) 在锁内核对代次、时序、槽位、管线占用及共享 MDSS 配置。默认路径按原始字节复制一次底图，包括标志区和补齐的图块。光标单独裁切到槽尾，最大 512 × 512。管线和寄存器位置对照 [Linux SM8750 DPU 目录](https://github.com/torvalds/linux/blob/master/drivers/gpu/drm/msm/disp/dpu1/catalog/dpu_12_0_sm8750.h#L83-L96)及 [SSPP 定义](https://github.com/torvalds/linux/blob/master/drivers/gpu/drm/msm/disp/dpu1/dpu_hw_sspp.c)。DP 只读共享配置，内屏尚未设置且现有配置不匹配时拒绝压缩翻转。UBWC 是帧缓冲压缩，DP 链路的 DSC 保持原有逻辑。

4K 使用 1ppc 加双 DMA / 双 mixer，与上游真机验证的 594 MHz CTA 4K60 路径一致；RGB565 只是线性回退的存储格式，不再触发宽总线。QHD 200/240 Hz 继续使用 2ppc，`DATABUS_WIDEN` 只随 2ppc 启用。压缩布局同时接受 AGX 和 Universal 图块描述，统一由 `SurfacePixels.h` 判定 UBWC。上述差异由 [external.py](external.py) 在临时构建树中覆盖 [DpExtTm03.h](DpExtTm03.h)、[SplitPlanTm03.h](SplitPlanTm03.h) 和 [DpOutputPolicyTm03.h](DpOutputPolicyTm03.h) 实现，I 基线源码保持不变。

1080p 压缩帧需 8,392,704 字节，比紧凑 BGRA 多 98,304 字节。仅实验编译启用 `Y700_TURNIP_DP`，将 [DpExt.h](../y700_dp/DpExt.h) 的两个槽位起点调整为 `0xfe0f8000` 和 `0xfe9fc000`，每槽 `0x904000` 字节。槽位都在内屏末尾 `0xfde14800` 与保留区末尾 `0xff300000` 之间。普通 I 版仍使用 `0xfe328000` 和 `0xfeb14000`。**实机前仍须核对新增区域的 DPU SMMU 恒等映射及固件占用。**

CTL1 翻转超时后，禁止写入两个槽位，直到确认延迟生效或旧输出停稳。DMA0 报解码错误时，下次提交恢复线性配置。若输入仍压缩，先切到清零的线性帧，重新设定模式前拒绝继续解压。停稳后清理旧压缩数据。[test_external.cpp](test_external.cpp) 同时运行复制线程的提交方法与 DP 输出代码，模拟 IOSurface、时钟、内存和寄存器，覆盖缓冲区边界、过期提交、光标冲突、延迟生效、停机失败、拔线和回退。

### 2K 和 4K 的内存与映射

这里的 2K 取项目现有的 QHD 2560 × 1440，4K 取 UHD 3840 × 2160。两种模式只接收与当前输出等大的单平面压缩底图。上表的测试均为主机模拟。核对了板级内存布局、生成的 DPU 页表和模拟寄存器，尚无实机 SMMU 寄存器转储或实际显存峰值。

根据 [布局函数](Layout.h) 及上游 `SurfacePixels.h`，4 字节像素的行距向上对齐到 256 字节，图块高度向上对齐到 16 行。压缩标志和图块均整页分配。预留量按完整容量计算，画面压缩率不会减少所需的地址空间。

| 模式 | 像素行距 | 标志行距 | 标志区 | 单帧含标志 | 两槽含光标 | 每槽映射页数 |
| --- | ---: | ---: | ---: | ---: | ---: | ---: |
| 2560 × 1440 | 10,240 B | 192 B | 73,728 B | 14,819,328 B | 31,735,808 B | 3,874 |
| 3840 × 2160 | 15,360 B | 256 B | 139,264 B | 33,316,864 B | 68,730,880 B | 8,390 |

板级 splash 保留区为 45,088,768 字节。扣除内屏线性画面后余 21,936,128 字节，实验版低分辨率外屏区占其中的 18,907,136 字节。即使用完余量，也容不下 QHD 双缓冲或单个 UHD 压缩帧。表中的两槽和页数按复制路径计算。按需分配两份可分散的系统内存，每槽含 1 MiB 光标区。两槽共约 30.27 / 65.55 MiB。四个窗口使页表从 146 页增至 214 页，固定增加 272 KiB。两项增量合计约 30.53 / 65.81 MiB，未计生产者 IOSurface、驱动对象或分配器开销。停流并确认映射回收后释放两槽。临时切回线性画面或直扫仍保留已申请的两槽。

| DPU 地址范围，左闭右开 | 用途 |
| --- | --- |
| `0x10000000–0x20000000` | 原有 4 个内屏桌面窗口 |
| `0x20000000–0x22000000` | 原有 16 个光标窗口 |
| `0x22000000–0x24200000` | DP 压缩槽 0 |
| `0x24200000–0x26400000` | DP 压缩槽 1 |
| `0x26400000–0x28600000` | DP 直扫槽 0 |
| `0x28600000–0x2a800000` | DP 直扫槽 1 |
| `0x80000000–0x100000000` | 原有恒等映射，包含启动帧和低分辨率外屏区 |

[DpWindow.h](DpWindow.h) 为两种路径各预留两个 34 MiB 的设备虚拟地址窗口。[DpMemory.inc](DpMemory.inc) 在 DP 输出锁内分配并固定托管页，分配与清零期间释放内屏锁。[DpBank.inc](DpBank.inc) 复核 DPU 流匹配、上下文、TTBR0、TCR、故障位和物理地址宽度。03 在接管 SMMU 前核对探测时的 SMR 和 S2CR，DP 使用期间也核对启用时的 SCTLR。通道号相同但配置发生变化时，暂停复用和回收映射。在内屏事务锁内逐页核对 4 KiB 只读映射，每槽末尾映射已有的 16 KiB 零页保护区，剩余页无效。写入后清理 CPU 缓存并重新检查映射状态。同步超时保留内存，内屏发生故障时推迟恢复共享上下文，直到外屏确认停稳并撤销映射。

双路使用同一组标志区与像素区地址，右侧从 x=1280 或 1920 开始读。双路光标仅在 DMA2 空闲时启用。CTL1 提交后同时检查两路地址、格式、通道顺序、步幅和光标。任一回读不符都保留前后槽。03 在内屏回退且 DP 仍占用映射时推迟恢复共享 SMMU。最后一个窗口释放后核对页表基址高低位与同步结果，未确认时保留停流请求，后续停流可重试。线性回退始终使用原有 A 区，4K 回退按 RGB565 容量写入。复制路径下，UHD 每秒 60 帧约复制 2.00 GB 有效数据，未计源读取、缓存及 DPU 取图。实机帧率和带宽仍需测量。

### 可选的 IOSurface 直扫

实验内核仅在启动参数 `ydu=1` 时尝试 QHD / UHD 直扫。GPU 完成后，核对 IOSurface 对应的内存描述符、使用计数权限、4 KiB 对齐的偏移及长度。固定生产者内存，仅映射底图的 3,618 / 8,134 页和保护页。仍需维护缓存和复制可见光标。直扫光标使用保留区末尾的 `0xff100000` 和 `0xff200000`，每槽 1 MiB，均在最大线性帧之后。

仅走直扫时无需额外的底图复制池。翻转期间最多同时持有两份生产者缓冲，内存描述符可能大于帧本身。若在寄存器提交前确定无法借用且状态安全，可退回复制。映射状态不明或翻转超时则禁止重交。旧帧在新帧确认或停流后撤销映射，完成 TLB 同步再释放使用计数及引用。

在显示连接期间，IORegistry 的 `ext-ubwc-direct` 和 `ext-ubwc-iova` 表示最近确认帧的路径及窗口地址。`ext-ubwc-frame-bytes` 是该帧的压缩布局容量，`ext-ubwc-pool-bytes` 是当时复制池内存描述符的总长度。两者不能直接相加估计显存峰值。实测还需记录生产者的分配量、并存帧数与页表开销。

[test_windows.cpp](test_windows.cpp) 在两种翻译模式下检查启动区、分散物理页、保护页、内屏同时扫描、错误页、分配失败、TLB 超时和延迟恢复。[test_external.cpp](test_external.cpp) 验证高分辨率单路与双路切换、延迟翻转、错误回读、光标跨缝、解码故障及停流重试。240 Hz 测试检查帧缓冲翻转是否保留 DSC 配置，不测吞吐量。

## 仅用公开源码复验

在 Apple Silicon Mac 安装命令行开发工具，使用 Python 3.11 或更新版、Git、patch 和支持 ASan / UBSan 的 Apple Clang。在本仓库根目录执行以下命令。上游检出目录应保持干净。02 和 03 在 I 核验之后都用 [CI 锁定的 elden 版本](../y700_ci/baseline.toml)生成翻页和 GOP 板头，PowerKit 还与冷恢复的头逐字节比较。仅复验公开源码时，可在新目录中按下列命令准备两个检出。已有对应版本时跳过下载和检出。若同级已有其他版本的 elden，请用 `Y700_ELDEN_SOURCE` 指定正确检出的绝对路径，保留原目录。

```sh
git clone --branch v0.15.0 --depth 1 https://github.com/yzddmr6/onepluspad-2pro-macos.git ../turnip-upstream-015
git -C ../turnip-upstream-015 rev-parse HEAD
git clone --no-checkout https://github.com/chenyuhao0628/legion-y700-gen4-macos.git ../chenyuhao0628-legion-y700 &&
  git -C ../chenyuhao0628-legion-y700 checkout --detach 7852d821cf7c3cbd8ce0e70f8d89fdf22c5aaf76
python3 -B -u y700_turnipmetal/lab.py --tm03 --host-only
```

脚本核对上游提交，运行 GPU、Metal、帧布局、内屏、SMMU 和 DP 模型，结束时输出 `PASS TurnipMetal host models, public sources only`。不需要可启动镜像、私有输入、预编译包或本机校准数据。此模式不编译内核模块。

### 从源码重编 Metal 驱动

[公开查询测试](test_texture.py)使用 SDK 的 `MTLTextureUsage` 定义。只有用途为 0 时，`AdrenoTexture.usage` 才返回读、写、渲染和格式视图四个位（`0x17`）。其他值原样返回。内部描述符、实际图像格式限制、视图分配、UBWC 与 `framebufferOnly` 仍按存储字段判断。此测试不能证明特定格式可写或相机应用预览正常。

[独立构建器](texture_driver.py)在临时目录复用 v0.15.0 的构建脚本，先编译原版对照，再编译修订版。需要上节的上游 Git 检出、下节的用户态归档和清单，以及包含 [Mesa 固定提交](https://gitlab.freedesktop.org/mesa/mesa/-/commit/410402205e4a54f6b596f30afbfa48903b2a574b) 的本地 Git 库。构建不联网。宿主为 Apple Silicon，使用 SDK 26.5 和 Apple Clang 21（2100.5.3.3）。把 Meson 1.10.1、Ninja 1.13.2、Bison 3.8.2、glslangValidator 16.1.0 放到 PATH，Python 环境使用 Mako 1.3.10、MarkupSafe 3.0.3、PyYAML 6.0.3 和 packaging 26.0。

```sh
python3 -Bu y700_turnipmetal/test_texture.py
python3 -Bu y700_turnipmetal/texture_driver.py /path/to/mesa.git /path/to/new/TurnipMetal
```

由启动脚本使用的 Python 环境提供 Meson 及上述依赖。解压发行包还需要 PATH 中的 `zstd`。本机验证采用 Khronos glslang 16.1.0 的独立命令行工具，构建时设置 `-DBUILD_EXTERNAL=OFF -DENABLE_OPT=OFF`。

输出须为开发库、上游检出、Mesa Git 库和发行输入目录之外的新文件，父目录应已存在。程序会核对前端源文件、Mesa 补丁和 ABI 头、22 个内建着色器、发行编译器和缓存身份，再检查链接结果。输出是本地驱动可执行文件。完整插件还须与原版编译器、资源签名和 Project 的信任记录配套。

## 完整离线链接

新候选将 v0.17.1 写入本地驱动、设备树、菜单与 Project 文件。手工流程只在临时副本更新历史输入。`--rebuilt-i` 复用已核验的新 I 构建。回读旧镜像时，只有五份固定历史包及 [A16 七份候选](previous_release.py) 的完整 BOOT 摘要与实验选项、策略全部匹配，才采用原来的 v0.14.9 身份。两组各自的 Metal、视频、温控与截图校验保持独立。

新 TM03 构建（含 PowerKit 和 `--ports`）使用[签名配对检查](texture_bundle.py)。首次手工链接前运行 `python3 -Bu y700_build/pipeline.py fetch` 准备公开输入，并按上节准备编译环境。位于 `../cache/` 的驱动缓存缺失时，`lab.py` 仅从本地固定源码重编。它先核对发行包，再在临时副本中替换驱动并重签。编译器、缓存身份和 Info.plist 都沿用原文件。

独立 `--verify` 不需要驱动缓存。请使用构建该候选时的相同提交与工具链。它按完整 BOOT 摘要和档位识别五份历史包。新候选必须匹配重签后的驱动和资源清单摘要，同时通过完整 Project 比对与信任检查。TM02 继续使用原预编译插件。

**首次构建请用[独立重建流程](../y700_build/README.md)**。它从原始 v4 和厂包生成 E、I，再用 `--rebuilt-i` 回读本次构建的内容。以下手工流程仍按历史 I 文件的固定摘要检查。

在本仓库所在目录的上一级准备以下输入，全部留在 Git 之外。

历史 I 的 BOOT 和 Project 仍按固定摘要读取。试链接及新构建先按[历史输入的相机重编步骤](../README.md#4-构建-turnipmetal-03-候选文件)在独立工作目录生成并审计当前提交的 `camera/native-kexts`。不要复制旧对象或覆盖原来的目录和链接。

1. 按 I 版构建说明准备 `bin`、`work`、私有输入及当前树的 `y700_usb3/stock_phy.inc`。保留 I 版 `peripheral-build/i` 下的完整工作目录，包括 `combined/EFI/DARWIN`、`combined/project.packed`、`combined/project.trustcache`、`apps-exp/VERSION` 和 `host-deps`。实验锁定此次 I 构建的哈希。
2. 按上节准备 elden 板级源码，并将上游 v0.15.0 源码检出到 `turnip-upstream-015`。从同一发布下载 `prebuilt-manifest.json`、`erhai-prebuilt-kernel.tar.zst` 和 `erhai-prebuilt-userland.tar.zst`，放在 `turnip-inputs`。
3. 在仓库根目录执行下列命令。使用 I 版同一台 Mac 的 SDK 和 Unicorn 2.1.4。

```sh
export PATH="$PWD/../bin:$PATH"
export PYTHONPATH="$PWD/../peripheral-build/i/host-deps"
export Y700_UNICORN_PYTHON=/usr/bin/python3
bash check.sh
bash y700_dp/test.sh
python3 -B -u y700_turnipmetal/lab.py --tm03
```

主机测试覆盖 GPU 设备模型、Metal 资源依赖、回收、通知、编码变体、五种分辨率的布局边界、光标、超时与空画面。Apple Clang 下，GPU 测试仅在临时副本初始化一个占位变量并给模拟方法改名，避免 Mach-O 汇编别名重名。保留原断言、地址检查和未定义行为检查。测试没有执行真机着色器或实际显示扫描。

## 本地构建和回读启动候选文件

使用上节的本地输入和环境变量。输出目录必须是仓库外的新目录。第一条命令包括完整链接和回读，第二条命令可单独复验已有候选文件，无需重新链接。

```sh
out=../turnip-build/TB322FC-TurnipMetal-03
python3 -B -u y700_turnipmetal/lab.py --tm03 --boot "$out"
python3 -B -u y700_turnipmetal/lab.py --tm03 --verify "$out"
(cd "$out" && shasum -a 256 -c SHA256SUMS)
```

[boot_image.py](boot_image.py) 只挂载临时文件中的 Project 卷，沿用六个文件的原有 inode，按新插件的目录和权限写入。使用已有签名更新 Project 清单，保留系统的三个信任层。卸载后检查 APFS、压缩与还原，复用 I 版封装流程。回读从 BOOT.BIN 重新解析四段长度，核对内核及外设、设备树、启动参数、Data、Project 全部文件、代码签名、触控坐标和传感器包。

候选目录包含 `EFI/DARWIN/BOOT.BIN`、`EFI/DARWIN/erhai-sensors.pack`、`SHA256SUMS` 和 `boot-args.txt`。保留 I 系列及显示、外设参数，使用本地 v0.17.1 版本标识。v0.15.0 GPU 使用 `sm8750-gpu-mem-ws-reserve-mib=1536` 保留窗口服务的显存额度，移除旧驱动专用的五项参数。默认未启用 `ydu=1`。BOOT.BIN 是引导程序读取的文件，长度会变化，请勿将它作为原始分区镜像或套用等长差分。上述输出仅供本机使用，不随仓库发布。

## 真机验收顺序

1. 单独启动内屏。检查日志中的 `Y700 UBWC VIG0/1: ready` 和 `Y700 UBWC first latch`。前者仅说明启动布局匹配，后者表示第一次压缩帧翻转已确认。记录 WindowServer 的实际分配量和方向。核对登录画面、色块、952 像素接缝、光标、四档刷新率、旋转及休眠唤醒。原生横向 3040 × 1904 输入仍不接收。TM03 另测合格的全屏放大压缩帧。截图工具只读原生 UBWC 布局，应拒绝缩放压缩帧。
2. 核实保留区后再连接 DP。先测 720p、1080p，检查 IORegistry 的 `ext-ubwc-active`、`ext-ubwc-fault`、`ext-front` 和 `ext-flip-failures`。验证两屏同步使用、光标、刷新率切换及热插拔，观察 GPU 错误与复制开销。CPU 复制路径的持续帧率尚未测量。
3. 先试 QHD 60 Hz，再试 UHD 30 / 60 Hz，最后试高刷和 DSC。核对 `Y700 DP UBWC` 日志的 bank 和每槽页数，查看 `ext-ubwc-iova` 是否在两个窗口基址间轮换。高分辨率的 `ext-front` 仍指向线性 A 区。检查接缝、光标透明度、热拔插、睡眠唤醒、模式切换后映射释放及内屏连续显示。确认无 SMMU、UBWC 解码或欠载错误。共享配置不匹配、分配失败或映射不可信时拒绝新压缩帧，持续收到无法显示的帧可能停在旧画面或黑屏。
4. 默认路径通过后，以 `ydu=1` 单独验证直扫。确认 `ext-ubwc-direct=1`，地址在两个直扫槽间轮换，首次直扫且未发生复制回退时池容量为零。比较相同负载下的帧率、延迟、内存和功耗，检查退回线性、双屏休眠及热拔插后 IOSurface 是否释放。

## 来源与许可

TurnipMetal 适配仅提交适配源码、测试与文档。独立新增且带 `LicenseRef-MITNC-1.0` 标识的部分沿用仓库的[源码可见许可](../LICENSES/LicenseRef-MITNC-1.0.txt)，含适用主体限制。补丁上下文、上游摘录及第三方实现保留原有条款。参见 [NOTICE](../NOTICE)、[原项目许可](../LICENSE) 和[第三方许可目录](../y700-macos/LICENSES/)。

| 来源 | 在本次适配中的用途 |
| --- | --- |
| miaoyu114514-coder 的 [29b27ce](https://github.com/miaoyu114514-coder/Y700-macOS/commit/29b27cecc430568be41aa9b692626b3a2fd43341) | 转用其四档时序与故障恢复模型，保留 BSD-2-Clause-Patent 标识。参考其板级固件配套和镜像回读方法。对方的 TB322FU 实机数据仅供参考。 |
| yzddmr6 与贡献者的 [I 版上游基线](https://github.com/yzddmr6/onepluspad-2pro-macos/tree/190aa67ffd3069f0e4b33e0123f2e9b8c246e615) 和 [v0.15.0](https://github.com/yzddmr6/onepluspad-2pro-macos/tree/c5dee36fa8637bc6b558168fc0609f5ae8750547) | 在临时目录组合显示模块、测试模型和帧布局头文件。DpuFlip、NativeGopDisplay、GpuFrame、SurfacePixels 和 DpuUbwc 沿用 BSD-2-Clause-Patent。 |
| [DP 补丁](../y700_dp/upstream-533.patch)、[live.py](../y700_dp/live.py) 与 [DSC 适配](../y700_usb3/coexist/qhd240/dsc8/) | 复用 I 版外屏实现，保留文件级声明，包括 GPL-2.0-only 的编码器与传输配置。 |
| [上游来源说明](https://github.com/yzddmr6/onepluspad-2pro-macos/blob/c5dee36fa8637bc6b558168fc0609f5ae8750547/NOTICE) | Mesa 补丁沿用 MIT。缩放头文件 DpuScaleLut.h 由外部检出目录提供，标有 [LicenseRef-OnePlus-C34-Stock](../y700-macos/LICENSES/LicenseRef-OnePlus-C34-Stock.txt)，该记录仅说明来源。 |

本次合并未纳入上述原厂表、预编译 GPU 对象、TurnipMetal 插件、Apple 文件、个人设备数据或链接产物。完整链接只用于本地检查，请遵循仓库关于合并二进制的分发限制。
