<!-- SPDX-License-Identifier: LicenseRef-MITNC-1.0 -->
# FC 1.0 功能与覆盖清单

> 2026-12-28 独立复核：[Metal4 绑定、整树源码收据、对象平台与 FC UFS 五槽](AUDIT_20261228.md)。新增的是定向红绿证据，不是全栈或目标机验收。

该表面向持续集成，不是“已支持所有功能”的宣传表。正式独立 pin `ccfdb606` 配 OnePlus 1.0 `4c19514`；源码、硬件核心、软件编译器、用户态目标驱动、真机是五个不同证据层。原 README 的支持表晚于或早于源码时，以该 pin 的明确返回值和目标 runtime 测试为准。上游自己声明 Metal4 仍有部分未支持，FC 禁止把 NO 改为 YES 来填表。

**独立实测**：[核心与修正结果 JSON](coverage/results.json)，[逐项覆盖汇总](coverage/summary.json)，[第二轮实际适配](CONTINUATION.md)，[第一轮构建与完整性](VERIFICATION.md)，[最后54组及USB独立修复证实](coverage/final-aggregate.json)，[目标准入/下一阶段逐项矩阵](NEXT_TARGET.md)。

- [OnePlus 参考 217 条](coverage/oneplus-reference-1.tsv)：按固定 `tests/host-tests.toml` 顺序分为 5 个 TSV；[旧 FC 236 条](coverage/fc-vendored-reference-1.tsv) 亦分 5 个 TSV。实际参考结果含 source recipe SHA256、stdout 原始日志 SHA256、退出码、sanitizer 结果和失败/复验历史。这些不是本候选测试的合计。
- [192 个独立 AIR 测试](coverage/air-compiler-1.tsv)（3个文件）全部本轮 verbose 复验 PASS。Clang/LLVM和公开 Mesa 完整真实编译，92.204秒不是 GPU 硬件速度。
- [native Mesa fake-kernel 43 个主函数直接调用](coverage/native-backend-functions.tsv) 对应第一轮实测 PASS；[91 个上游布尔能力查询](coverage/metal-capabilities.tsv) 均单列 YES/NO/条件；[362 个实际设备 API 用例](coverage/metal-api-device-1.tsv) 分5个文件，逐条明确 DEVICE_PENDING（其中刻意故障用例不执行）。399 个 host conformance shader 无错误并非362个API全部运行。

## 图形与计算

相对路径除另标者均指固定 TurnipMetal 树；源码候选中的核心和编译器是同一 pin，FC 原创组件独立保留，原第三方版权/许可不移除。

| 功能 | 源码级绑定 | 已有实际离线覆盖 | FC 剩余限制 |
|---|---|---|---|
| 核心内存/统一内存/heap/import | `kernel/GpuMemory.cpp, GpuSpace.cpp, GpuResidency.cpp, GpuSurfaceCache.cpp`；`driver/Memory.mm, Heap.mm, Buffer.mm` | 13套核心，真实模型 memory、imports、budget、purgeable、purgeRace、surfacePages；native `smallAllocationsShareMemory, aRangeIsReusedOnceTheGpuIsDone, theHeapMovesUnderCommandsBeingRecorded` | 目标连接及实际 GPU/CPU 一致性未证 |
| 四环、调度、对象退休、跨进程事件、故障恢复 | `kernel/GpuScheduler.cpp, GpuTimeline.h, GpuDevice.cpp, GpuWindows.cpp`；SoC `A830Rings.cpp` | 配对 kernel、gpu-device 的 promises、fairness、desktop、recoveryOfBoth、clocks 等；retirement/notifications，第二轮 core 再通过；native eventsCrossProcesses、aClosedQueueFinishesItsJobs | 中断/硬件寄存器真实时序、KC |
| Sparse/页表/动态 residency | `kernel/ArmSmmu4K, GpuResidency.cpp` + `driver/Sparse.mm, ResourceStateEncoder.mm, metal4/Queue4.mm` | page-tables，真实四环 sparse bind，native addressesGetMemoryPageByPage / tilesAreWhereTheHardwareLooks；ARM64e 三个页表对象实编 | Sparse Metal API 目标权限和硬件实际读写 |
| Metal3 渲染/compute/拷贝 | `driver/Draws.mm, Dispatches.mm, BlitEncoder.mm, Transfers.mm` | native drawsFromMemoryAreLikeOthers、aSecondaryMapsAttachments、theDispatchSetsTheThreadgroup、argumentsAreCopied；AIR stages/commands/memory/builtins | 目标 framework base class 与实际渲染 |
| Texture 格式/UBWC/压缩、sampler、深度/模板、多重采样 | `driver/Formats.mm, Texture.mm, Texture+Bytes.mm, RenderPass.mm` + Mesa | native aCompressedSurfaceIsDrawnAsTheDisplayReadsIt、depthAndStencilMayBeTwoPictures、equalSamplersShareASlot、aLargerStencilKeepsItsEdges；AIR stages、conformance shader 399/399 | 实际 UBWC GPU↔DPU 同步和 MSAA、正确像素 |
| PSO/函数/库/专用 cache | `driver/Pipeline.mm, Compiler.mm, DynamicLibrary.mm, LinkedFunctions.mm, metal4/Compiler4.mm, Archive4.mm` + `compiler/libraries.cpp` | pipeline-variants，AIR tests/stages、commands、raytracing，正式完整 compiler → NIR/Vulkan；固定 shader_abi、bundle provenance gate | 目标编译服务、dyld cache 和 bundle/签名验证；stateful dynamic libraries 上游 NO |
| Metal4 Queue/Allocator/Compute/Render/argument tables | `driver/metal4/Queue4.mm, CommandBuffer4.mm, ComputeEncoder4.mm, RenderEncoder4.mm, ArgumentTable.mm` | core order/hazards/retirement + native commandsBringPipelines、argumentsAreCopied、aJobEndsWhereACommandBufferDoes；AIR commands 与 stages；具体设备 case 列表 | 目标协议、真实 Metal4 调用与跨 render-pass |
| Metal4 TextureViewPool/CounterHeap | 前述两个实际 runtime + 本地 `MetalRange.h`；地址/range核验进入 CommandBuffer4/ComputeEncoder4/RenderEncoder4 | 90,000 个真实共用策略范围组合；native aPoolIsAsLongAsItsSlotsLieApart，core clocks | Objective-C++ SDK 构建还缺，真实 timestamp、Metal API未运行 |
| Indirect command buffers/tessellation | `compiler/commands.cpp, tessellation.cpp` 与 `driver/IndirectCommands.mm, Draws.mm` | AIR commands19例，native drawsFromMemoryAreLikeOthers、patchesFromMemoryAreLikeOthers、longRangesFromMemory，实际 shader 编译 | mesh in ICB 上游明确 NO，真正间接绘制/硬件 |
| Tile/imageblock/memoryless/partial | `compiler/imageblock.cpp, memory.cpp` + `driver/RenderEncoder.mm, RenderPass.mm, Draws.mm` | AIR tiles10例、native aTileFunctionRunsForEveryTile、onlyTilesOfTheRenderAreaAreDrawn、memorylessPicturesTakeNoMemory/MemoryGetsItsPagesOnce | 不宣称完整 Metal4 tile 所有入口；少数 API 明确拒绝，设备验证必需 |
| Mesh/Object shader | `compiler/mesh.cpp` + `driver/MeshDraws.mm` | 10个真实 AIR→软件 shader测试，包含工作分配/容量/对象序列；device inventory Meshes | 上游 mesh ICB 返回 NO；FC mesh draw target未验 |
| RT/加速结构/函数指针 | `compiler/raytracing.cpp` + `driver/AccelerationStructure.mm, AccelerationEncoder.mm, FunctionTables.mm` | 15个真实 AIR RT case（triangles、距离、实例、查询、回调/函数）；native structuresOfAnySizeAreBuiltAndCopied | 上游 RT 由 `_gpu->limits.rayTracing` 动态决定；motion blur/curves/CPU deserialize 等 NO；FC硬件未测 |
| Tensor/SIMD/FP16/ML | `compiler/tensor.cpp, matrix.cpp, simdgroups.cpp, builtins.cpp` + `driver/Tensor.mm` | tensor6、matrix12、builtins30、memory22、stages68、其余命名 AIR ledger 逐例通过 | 上游多平面 tensor NO；系统 ML encoder 是 Apple runtime 交接，MLX/PyTorch/llama.cpp/实际吞吐未跑 |
| OpenGL / OpenCL / WebGPU / Metal app | OnePlus `Sm8750Gpu.json` 以 `AppleMetalOpenGLRenderer` 与 `TurnipMetalDevice` 绑定 | GPU/Shader 的上述底层模型；设备案例/协议表另列 | 无独立 OpenCL 安装或执行证据，不能推导 Steam、WebGPU 或 iOS App Store App 在 FC 运行 |
| SoC 电源、频率、带宽、温控/CPU | `A830Rings, Sm8750Rpmh, Sm8750GpuPower, Sm8750BandwidthVotes`，FC v5 私有命名 | 505 GPU 电源检查、五槽真实 provider，CPU/UFS/两显示票，bin/恢复/上游平台参考模型，9个真实 ARM64e C 对象 | FC rail/OPP厂商校准、LLCC真实写、CPU boost实机与完整符号闭环 |
| 完整目标驱动和系统 | 51 个实际 `driver/**/*.mm` 编译入口、SDKSettings 独立哈希、每文件依赖摘要 | 目标 SDK 拒绝3反例、实际公开主机编译器/原生后端、目标 primitives | 合法匹配 SDK/KDK、shared cache、完整 driver contract、用户态和 KC 共同链接/授权及真机未完成 |

## FC 外设、显示与系统功能

| 功能 | 实际候选/对照 | 独立证据 | 保留的边界 |
|---|---|---|---|
| 同一外屏切档失败与复用模式号 | [第五轮：已确认时序恢复](DP_MODE_RESTORE.md)；普通 DP 和坞配置均保留实际停流后才续切 | 真实生成的 FC worker/GOP：两套 × 五场景，100 个判断旧 16 不符→新 0；五组显示回归通过 | 未测物理链路/真实 VSync；未限流所有未完成翻帧 |
| 屏幕原生竖幅编码几何 | [第四轮：FC 编码矩形转置](PORTRAIT_ENCODING.md)，AVC/HEVC8/Main10 共用同一尺寸谓词 | 216 项主机判断旧 48 不符→新 0；横竖 12 组 Y/UV 逐字节复制，保留 256 MiB 预算 | 非硬件录屏实测，不新增 8K 或默认 TM03 功能 |
| 内屏夜览白点（编码像素域） | [FC 颜色工作函数和固定上游转换](PANEL_COLOR.md)；先编码白点，再按 DSPP0/1 各自校准、最后调暗 | 同一 721,379 个断言：旧路径 458,490 项不符→新候选 0；133 次双半屏工作回放 | 不是色度仪测量、目标驱动加载或传感器 True Tone 验收 |
| 内屏双 VIG、UBWC、60/90/120/165 Hz、ShowDirty | `display_candidate.py` 真正重建 FC DpuFlip/GOP，五槽符号；旧算法 anchor 已核对 1.0 GpuFrame/SurfacePixels/四声明 | panel，cursor，color，bands，DP 独立5组全过；真实模型 20 phases×5档含144测试、panel顺序和错误恢复 | 144/30Hz、真实亮度色温/刷新率不是已启用或实机成功 |
| DP 2K/4K / DSC / drain | 原FC `external.py, DpDrain.inc, SplitPlanTm03.h` 与实际worker有界relock | QHD240/DSC、4K60模型、SMMU窗口、各种 late latch、拆拔；上游 DSC C++ 参数常量错误修好后原模型3084检查通过；新FC完整DP独立lane通过，200/1500ms relock/gone现源边界及代际/拓扑拒绝 | 5K/外屏音频 PHY/真机未启用；stock_phy 合法原始表缺 |
| USB | FC 实际 Sm8750Dwc3 pending-off 修正和 LogCursor reader 长gap/时钟回退，保留双端口所有权和原访问权限 | usb-sleep、host-session、notification、dock power 等独立 host、纯 PTY relay；严格新旧 ring writer race/settle/overrun/resume/clock retreat；二次独立审查实证修复长gap下未满环倒退/撕裂header、满环旧partial拒绝；满环估计不冒充准确圈数；DP 模型已验恢复 | 目标 KC 等时提交/PHY/USB3实际速率未验 |
| 蓝牙 | FC 实际 H4TxPolicy / pump / BtBringup 运行时保帧和 LeScanPolicy，睡眠连接更新 bit2、多核重复过滤字段，原 setup 即时取消与会话 credit 保留 | 模拟首字/CTS/1000ms timeout/wake、256 掩码及1024过滤/优先级组合；候选实际8套原始完整HCI/H4/NVM/host/Tty/IRQ/bringup | 无直接复制对方 SRS/语音/AWDL板级接口，真实 BLE/A2DP/HFP未验 |
| Wi-Fi | FC 实际 header view TX，原 DTIM、授权/分类、owned payload不改 | 5041 TX 对照，分段/回压/生命周期；两源 DTIM一致，另有 wifi-datapath、PCIe sleep、SAE/AWDL ABI 的参考行为 | 不宣称吞吐、160MHz、AWDL、roaming新移植；WCN授权原始固件未取得 |
| VPU AVC/HEVC/VP9/AV1、编解码 | FC 实际 VideoSession 正常流减日志、每帧corrupt/overflow零输出+后续恢复、有界VT spare复用；原第一错误/OPB/credits/heldReply保留 | 实际候选全部4套bringup/encode/zerocopy/IRQ、16,514有界spare组合；corrupt/overflow下帧、异常token、readonly、fatal与真正recoverSession重验；旧 owner回执 | 保持FC独有禁止重复current-token Dbuf及取消/错误回执；VT目标对象和真实硬解/相机仍待验，未宣布整核心重启或新encoder特性 |
| 音频/DP/扬声器/耳机 | 保持 FC route；GPR 源同一；实际六路重探计数及 PCM16 gain 曲线精确舍入、不把 OnePlus Playback 新图直接替换本地 | 候选11套原始音频+真实 amp probe body，6,619,136 PCM pairs、131,072越界gain、598重探行为；两侧PCM 16/32位容器协议 | 真机 HAL、24bit DP、耳机优先与板级 amp 校准未验 |
| 相机/ISP/对焦 | FC 实际 CameraStream 同一CPU-owned RAW 的 AE 重复 cache sync 消除，AE-only 保留行同步；保持 FC 传感器/姿态/板接口；OnePlus 新 AF 不直接作为FC | 实际完整 camera/camera-extension-isp 候选均PASS；前后各14 whole sync、3 AE、0重复行同步，AE-only256行；上游 focus 参考通过 | 原 FC 镜头模块、厂商 OTP、AF 实机与接口适配仍要验 |
| 传感器/True Tone/旋转 | SensorsPack.c 两侧完全同一；实际FC sensor publication即时发现和keyboard相关唤醒；保留 FC guard/真实传感器 pack 边界 | 实际FC 4原lifecycle/ALS/rotate/core＋新增通知/discovery（61 fallback deadline）均PASS；原旋转4917、wire240009、fixed1205161、orientation7591检查 | 不生成/伪造 FC 私有校准包；True Tone真实温度/光传感未验 |
| 触控/笔/输入法/K1 | FC实际 Nt36536 原codec/rotation/HID加100ms丢失release策略；保持DMA与映射；实际 K1 owner generation；FC物理键原表 | 65536物理键原始采样、原 debounce/HID；32 K1 combos/真实ObjC对象；6个真实FC touch suite（原5＋真实pen成员函数816组合）；参考OSK | 真实笔压/倾角/橡皮/掌拒、FC传感器与输入响应未验 |
| 充电/电池/功耗 | 保留 FC 原有保护/温控、阈值和电源角色；修复笔充电init非零请求在途的同PD休眠收尾，不导入另一机型泵电流 | 实际FC PenChargerSession 原14+新增2函数，旧GPIO EPT/LVP保护保留；power-battmgr/charge/wire/telemetry/source/seam/control、ADSP、pump session、CPU hold等参考模型；UFS实际模型和五槽票 | 无快充瓦数、续航、物理热限制证明 |
| UFS / I/O 队列 | 实际 FC timeout先回收，原回调 hint 并入，保留 sparse tail，只确认 G5B×2 快照才 boost | 延迟IRQ、三类 deadline、回调/四线程、128/2048 locks 与 lease、参考 reset/coherent DMA/hibern8；APFS临时文件 swap通过 | 不改 WriteBooster、分区、gear；FC真实 IOPS、1TB/sixSKU、容量映射未知 |
| 双马达 | 本地 one-sided retry 保留健康侧 | 499/500ms、时间回退、双故障和真实 arm64e 芯片模板 | 原厂波形、目标 pulse 驱动和双马达实机 |
| 系统睡眠/LLCC/RPMh/CPU | 保留 FC 原 sleep/gate；模型对照新上游公开策略 | kernel-llcc-island、kernel-rpmh-cache、kernel-ipcc-s2idle、kernel-pdc-wake、scheduler、cpuidle、pm-wake-cancel、sleep-forensics | 真实 XNU patch 链未组装，FC 电源/中断/LLCC 不能以 OnePlus 模型代替 |
| 私有输入/引导/系统 | 不修改授权、签名、防回滚、DRM、个人设备数据或 boot 安全路径 | 只读边界、许可和实际缺件 gate | FC OEM校准与匹配Apple系统输入，设备、FU、6 SKU、BL锁定、dual system均独立待验 |

## 当前剩余优先阻塞

- 原始参考 453 条目前 **386 PASS、13 FAIL、54 NOT_RUN**。其中7条基线失败已有独立正向修复/候选结果（不能抹掉原失败）：OnePlus DSC非法 constexpr、FC物理键错误板表 oracle、FC raw 显示错误板尺寸 oracle、旧 shader pack 缺真实 hash_paths fixture、旧错误合同的2个未使用 host fixture helpers、旧译器 unheld-colors 完整5例，以及 library-compat 完整7例（两crate）。对应结果和原因均在 JSON。
- 原 FC memory-map / dynamic-memory 的**板级 reserve 范围未闭合**，属于重要阻塞，不根据另一设备补内存表。原 FC build-cache 缺合法 WCN7860 amss20.bin 及原 Git工程输入；旧 PR 检查缺被剥离的 .github 模板。两个 FDT transplant 原始测试编入 AArch64 SMC Checkpoint，x86_64 主机无法编译真实寄存器名；不削弱为伪造的设备监控调用。
- 旧 translator 两项原始 reference 因缺 nightly 与 LLVM 工具失败，已取得官方 exact nightly、公用锁和 CPU lavapipe；unheld-colors 在第一次资源中断后完成真实构建，5个原测试全通过，library-compat 两crate真实7例全部通过。不应与新 AIR 的192例 PASS 相混。
- 54条未运行按每项 TSV 分类：SDK/真实 KC/已链接 BUILD/真实 ZAP 固件备份缺件，及非本次授权范围的启动/安装/身份/安全机制。明确不接触实体设备、授权/签名、防回滚或个人固件。设备 API 的362例另算，所有真实运行仍待设备验证。
- 合法目标配套：Apple Xcode 26.1 的 `MacOSX26.1.sdk`（SDKSettings.json 独立可信摘要）、部署 build 的 KDK/核集合及合法 macOS27 shared cache、对应实际 target Metal driver；FC I profile 对应供应链校准与签名输入。先完成目标 ABI 和离线链接关卡，再谈实际功能，不能把 Linux CPU 模型通过当作 macOS 成品。


## 实际外围 arm64e 叶对象

[31个源/对象逐文件及六静态库、未链接符号的真实收据](coverage/peripheral-target-objects.json)。固定原FC source；真正clang arm64e freestanding、仅编译器自带头，不替代Apple SDK、不碰实体设备。Audio 3、Power协议9、Sensor15、共通只读parser2、USB firmware parser1、WiFi QRTR1；两次独立公开源导出与编译全部字节相同，六归档共259,272 B。21个正式上游C源本来相同，10个FC分歧/独有源保留，尤其原音频图、FC PortEvents/电源、传感器guard与标定加载，不声称TrueTone RGB或充电硬件已迁移。原主机测试覆盖在各 reference TSV，目标kext还要实际链接158个未定义符号条目所指的真实依赖，不能拿对象过关当硬件/驱动完成。
