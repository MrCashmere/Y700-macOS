# FC 1.3.0 配对迁移：验收与边界

**用途是审查这次源码合入，不是安装说明。** 实际被验证的是四个模块的 Linux 主机入口与指定输入。相同用例在多个工作树和 hosted CI 回放用于核对一致性，一律只计一次。设备从未接入，未构建/上传系统镜像，未创建发行或标签。

## 版本及实际改动

- Y700 之前的 main 为 `cf005115a2d38e364fbd815438f20564612f3bd7`；保留上一轮已审阅分支 `5910837720e40f71ca633b46d8f33f77fa05954b` 的帧诊断、触控意图和键盘几何。完整 1.3 功能提交为 [f741a888](https://github.com/MrCashmere/Y700-macOS/commit/f741a888714a7ef95f57732fb59de8008f67a6a6)。在跑旧 FC 颜色校验时额外找到两个过期摘要，因此第二次实际受测的功能源码为 [98076ac9](https://github.com/MrCashmere/Y700-macOS/commit/98076ac9a1b3e7940827c85ddb5cd993c924cc3c)，Git tree `3206f54bd21ecc2ce2e578c43e415f556e9a91d3`。
- [系统 S130](https://github.com/yzddmr6/onepluspad-2pro-macos/tree/58fbb28c3de8e10b79753f79461ecf30169f9f17)，tree `4bec91b65703ab3fc539384e7e970c6910a574ec`。严格从系统的版本锁取 [GPU G130](https://github.com/yzddmr6/TurnipMetal/tree/59a4371f7d77ec0a1c6a22aea0a7f6aa04f89cd7)，tree `8192e19c4582939650c21262c3a950307dad37b4`。Mesa `410402205e4a54f6b596f30afbfa48903b2a574b`，上游 66 条和 FC 9001 共 67 条逐条实际应用；对 87 个结果文件做指纹、完整 staging 钉 796 个文件，不只比较补丁标题。
- 默认源码识别和 UniToolKit 均为 `1.3.0/TM130`；历史安装身份仍为 `0.17.1/TM03/26C62`，嵌入的旧板级版本仍为 `0.14.0`。FC8 与 1536 MiB WindowServer 预算不变。旧版专用入口须显式 `--tm120`，不能当作新版结果。

## 新增 2,000 项，到底验证了什么

[完整一行一例的索引](rounds.jsonl)保存编号、用例名、预期、实测和状态；具体输入见每例字段以及各组生成器。编号 R1511–R3510 连续，四组各 500，无同名、无跳过、预期等于实测。拒绝不合法输入算“正确拒绝”，不是声称硬件功能成功。

|范围|执行的生产代码/入口|实测及实际修正|
|---|---|---|
|R1511–2010 GPU|G130 GpuDevice/Space/Memory/Residency/Scheduler/SurfaceCache 与上游 host Rig；FC family / XR10 策略接入 Capabilities.mm|100 项能力查询，400 项真实 core 与受控 host 对端的共享事件、时间线、提交/队列资源生命周期。ABI2→3 成组迁移；普通应用 Apple1–7，WindowServer 仍限 Apple1–3 且保留 XR10 既有门。G120 原本全局即限 Apple1–3，不宣称这里降低了前台卡顿。上游 host test 原来依赖主机恰好调度至两段 map 中间；改成仅在 GPU_HOST_TEST 中见证锁已释放，再用有界同步触发相同断言，不动真机路径。|
|R2011–2510 显示|FC 的 DpuFlip 原始 vblank 序号/时间快照、erhai-bench 分析器、lab 帧比较入口|旧 IRQ/poll 与新多 ring 记录清楚区分。旧 S130 在无法区分的同号 fence 上错误报出 2.0 ms；现在明确不给出样本。修复同一设备 JSON 只改空格/排版被当作两份数据的错误，保留真实不同设备与显式 synthetic 正对照。另测 10 个错误输入和原来的 7 条来源控制，错误字段不产生 traceback。|
|R2511–3010 外设|FC 既有 VPU/HFI 解码器、真实 IRQ clear/barrier/wake helper 和 VT selector 4 队列通知 helper|200 项空 RAW/令牌所有权、100 项 IRQ 通知、200 项队列处理。在原 FC 的 R2511，预期完成1/回排0，实际完成0/回排1；修正后符合预期。合法 AVC/HEVC 空帧准确归还，失败映射不遗留对象，通知以真正未读队首为依据。既有 GOP、纵屏、错误恢复不从 donor 覆写。|
|R3011–3510 系统|FC TSENS 遥测、原始热服务轮询、SCMI 快慢路径|250 项 TSENS、128 项属性撤销/恢复、122 项 SCMI。原服务在读值丢失时可沿用旧温度，单 CPU 域也可能被错误汇总成完整值；改成当前轮次有效性，缺失即撤销。只改数据新鲜度，不改原温控阈值、时序/安全边界。|

详细代码入口与迁移边界：[GPU](../gpu/README.zh-CN.md)、[显示](../display/README.zh-CN.md)、[视频](../peripherals/README.zh-CN.md)、[系统](../systems/README.zh-CN.md)、[板级](../board/README.zh-CN.md)。

## 旧门为何改动

FC 显示快照现在在同一锁内取序号和时间。原有 `v110/formats/gate.py` 与 `v110/formats10/run.py` 两个完整文件哈希仍指向旧生成头，导致 `unsafe-color-pair-rejected` **意外退出 1**，连应有的颜色配对拒绝流程都没走到。对比整个生成头，仅这四行快照代码有差异，旧头 `4c0d1809193653fb3eb70a48eb7ff98c99d4b7ff6402f42431decf0c0141c305` → 新头 `7206d43ed48dea7b106fb869cec9fecc818cfb59db724213b329e66fcd0e0e5a`；两处严格改钉新完整摘要，没有移除校验。复跑 4 门：非法颜色组合按预期 **3**、FC8 源生成 **0**、10-bit source-only **0**（407,513 个断言）、10-bit target 因缺每 surface 编码权限按预期 **3** 且没有目标输出。另修复历史 CI 登记遗漏的五个既有测试入口；来源路由 6/6、UniToolKit 61/61。工具包在 f741a888 本地重建和双引用检查：89,290 字节，SHA-256 `e87b418fa3943cdf1a53ca81904c40a27e03b68489164021d5e61d65db12f1f1`；这是只含工具的本机测试 ZIP，不是 Release。

## 如何复现和解读

- 复现输入准备、主机 2,000 项、额外 AIR 的命令见[源码入口](../README.zh-CN.md)。本次还实测错误 S/G、缺 Mesa 固定对象、输出已存在四种错误均拒绝且不破坏已有输出；结果在 [input-refusals.json](input-refusals.json)。物理板级额外门在 [board/evidence](../board/evidence/receipt.json)：160 预算、49 呈现、18 合成 A830 trace/6,038 次建模提交、5 个未链接对象；不计入 2,000。
- ASan、UBSan 已在 host 路径执行。本机 ptrace 阻止 LSan，明确分记，不说本机 LSan 已过。Hosted 在其余三个 lane 保留 LSan；GPU host Rig 中按 G130 自身 `tests/host-tests.toml` 的永久建模地址空间仅为该 lane 显式关闭 LSan，原因和实际参数均在收据中。
- 这里的“支持”是源码配对或 host 行为，不是 Apple SDK 目标签名/链接成功、真正的 IOSurface/Metal 应用、真实 VT 解码、触控/内外屏、FC8 睡眠唤醒或实测帧率；不是对 TB322FU 或锁定 BL 的认证。没移入 OnePlus 整板、OTA、校准、充电/温控、PMF 密钥/权限保护、没有匹配证据的触控 DMA 参数、4K120、AX 焦点。上游 IRQ 侧定向 CPU hold 需要 FC IRQ 路由、核/KEXT 成对和真实睡眠回归，保持单独阻塞。未连接设备、未执行任何刷写。


## 正式远端验证与可下载审计证据

改动前后分别触发 [首次 source CI](https://github.com/MrCashmere/Y700-macOS/actions/runs/53262978522) 和 [第二次源码 98076ac9 的 source CI](https://github.com/MrCashmere/Y700-macOS/actions/runs/53263292931)。这两次独立 runner 的准备、版本边界、板级、四组 sanitizer、上传均成功。分别实际取回 ZIP 检查内部记录，两个 ZIP 的 `rounds.jsonl` **逐字节相同**：583,480 字节，SHA-256 `5d41ed078d65d807b0a0aae00d57d50fb126b49d095de5dfed77a104e7a12413`。第二次 artifact ID `18450854365`，ZIP SHA-256 `c98a4ed29aedfac25409347b06ecb57cb9dc4c334e84f8c1d68a5be923176faa`；前一 artifact `18450489864`，ZIP SHA-256 `9df035dce29d367e1a4d575d096d3b374efde0c96aa615cdc47c6ed42da8211b`。项目内保留[改进类型判定前的 CI 汇总](ci-before-oracle.json)及各组 receipt，便于在线 artifact 过期后离线核对。

|分组|500 项原始行 SHA-256|
|---|---|
|gpu|`10e116c42facaf20155c8fea113cf444c91db95944b1f2769ad947619dbfc656`|
|display|`207b224dd4cd9e9a4ab95c54a8bd26736b94473d9e538b2152d887030b787aea`|
|peripherals|`035eeb79b8e09a7d20fff2f7c5b831de131afa6d50c273e955c6a469efb19821`|
|systems|`431fa1c26077be7dd51c550a510945b2d98d7026b5dd1d65f5223e68cf80074f`|

本地从第二次源码 98076ac9 重新执行正式 `lab.py stage`，当时完整 stage.json SHA-256 为 `4c77870319e4fe8369e1b4333e51f5b3e8ea6db0386d31b3cec3fc7c0523bd6a`，与第二次 hosted 内部收据完全一致，796 个已暂存源码摘要可逐个核对。两个功能提交的这批实际导出文件逐一相同，两行差异只在旧颜色 gate 的预期摘要。

两个 Linux 本地完整正式入口也从干净源码各自重新编译、四组逐号运行结束；不是拼接四份既有日志。[正式功能 f741 本地回放](local-source-replay.json) 和[更早内部集成树本地回放](local-integration-replay.json)所得 583,480 字节总索引及四组原始摘要均与两个 hosted run 完全一致。本地额外回放不重复计数。

下载完整 Git 工作树后，可在此证据目录执行 `python3 -B verify.py` 或 `sha256sum -c SHA256SUMS`；前者还核查总索引、唯一名/连续编号、每行实际值和四组范围。它们仅**校验已跑的记录**，不是重跑测试，重跑应使用上面的 `lab.py bugs`。

### 图形源码迁移不等于 Metal 桌面实测

同一 G130 导出明确包含 [f24afce](https://github.com/yzddmr6/TurnipMetal/commit/f24afce) 的 IOSurface 共享事件 ABI 以及 [d0b2421](https://github.com/yzddmr6/TurnipMetal/commit/d0b2421) “仅 shared 使用 IOSurface” 的配对修订；没有将普通 MTLEvent 也当成跨进程共享。纹理层级方面，包含 [dc75df8](https://github.com/yzddmr6/TurnipMetal/commit/dc75df8) 的宽/高/深共同匹配和 [613af4f](https://github.com/yzddmr6/TurnipMetal/commit/613af4f) 的尾部及 texture view 处理；保留上游对应源码不等于已经在 Y700 桌面量过 blur。队列采用 [5a12daf](https://github.com/yzddmr6/TurnipMetal/commit/5a12daf) 的本队列工作完成后释放；sampler 纳入 [ca5ca2f](https://github.com/yzddmr6/TurnipMetal/commit/ca5ca2f) 的 NaN/负零处理，历史 R150 已单独覆盖正负零，未把它重新算成新增缺陷。

### 最终汇总入口的类型修正与冻结点

从现有的 500 条真实显示样本构造四个隔离对照，新旧入口逐一实跑：旧版误收 `false == 0`、嵌套 `true == 1.0`、溢出指数 `1e309`；现在三者明确拒绝。合法 JSON 数值 `4` 与 `4.0` 在两版都接受，不能用比较序列化字符串取代数值等价。12 条极端/嵌套/正负对照现在在每次正式 `bugs` 入口执行但不计数，原 2,000 条逐项仍全部通过。见[回归收据](json-oracle-repair.json)。

因此最终功能源码冻结在 [61525291](https://github.com/MrCashmere/Y700-macOS/commit/615252917aa2b1345b4be125cdc846a8f1ab9747)，Git tree `7a4bd24b544fceaf7284468129edda0bccbbdf66`。相比 98076ac9，只增加阶段证据与上述汇总校验，未修改板级、驱动及场景生成器。后续封存提交只改本 evidence 目录。

[冻结源码最终 hosted run 53264515516](https://github.com/MrCashmere/Y700-macOS/actions/runs/53264515516)，所有步骤 success。实际取回归档 `18452227594`（42,677 字节，ZIP SHA-256 `db3d7ceb4a3f2f86a5e48589bc2d78f3a28711d3661d11f971f9545b320c0a64`），重新核对 [最终原始 CI 汇总](ci/verification.json)、四组收据与 2,000 行。严格类型校验下，总索引与前两次 hosted 及两次本地 replay 逐字节一致；冻结后的本地 stage 与 GitHub 同 SHA-256 `929a1ba854ad5c2a3be098c79e17a8cda0a8ed17ae3b5cc9454da5ce22a821be`。三个 hosted、两次本地都不重复记数。

## 独立运行的 AIR/软件 Vulkan 与历史回归

**新 G130 285/285，旧 G120 271/271，均不计入新增 2,000。** 两套使用 LLVM 21.1.8 和对应版本的 Mesa 补丁，分别真实编译出 compiler.so 和 gpu.so，实际逐个调用上游方法；285 份/271 份原始方法日志的 SHA 全部重新核对。新 G130 的三个时间比较用例由隔离进程运行，既没有伪造编译时长也没有跳过慢方法。它们能证明这些软件编译/执行输入的结果，不证明 Y700 上物理 GPU 帧率或能效。

- [G130 完整原方法表](air-g130-methods.json)：285 个不同测试，0 跳过/0 预期失败，SHA-256 `d2951804ecaa611a8bdc0520b0a4375fcd1f74033fcda7e54159fe6bc429cd45`。G130 compiler.so `91fbbad8043747aaff6e2f827b0931b23932b6d72dcf5589b020ff9ade011e8a`，gpu.so `405291aea5cbd5ba7f60b5d35daf2de1550368d53ed53ca45d590f23f2b64c9e`。
- [G120 旧 271 行](air-g120-methods.json)，SHA-256 `2f7c6fd9f62c4434ee957d50a6b5fed1f090152f7d192903b1323f17c90745fb`。本次先真正遇到两代软件 Vulkan 链接失败：独立开发前缀没有 libexpat 共享运行库，链接器误用非 PIC 静态档案。保留失败记录；从原签名 Debian 索引核实 libexpat1、zlib1g 两包的版本和 SHA，Meson 清缓存重配，再确认链接命令选 .so。恢复后同一真实 Mesa+上游源、无测试修改，实跑两代所有方法。见 [G130 构建收据](air-build.json)、[逐文件输入等价性](air-input-equivalence.json)。
- G130 开始较早的 Mesa 对象构建使用同一固定 67 补丁及编译器输入，提前目录与最终 461 个 Graphics 文件比较，457 个相同，唯四差异是 host Rig、GPU_HOST_TEST 探针与 NOTICE；没有一个参与 AIR 编译。恢复时更直接用最终暂存源码的 upstream build.py 编译两个共享库并链接全部，随后在内容逐字节相同的正式测试源上执行。没有把一次只编了对象或签名的操作写成执行完测试。

- **历史基线** `5910837720e40f71ca633b46d8f33f77fa05954b` 的 R1–R1510 本次完整重放 **1510/1510**（含旧 G120 的 271，不加第二次）。**1.3 集成本地功能树** `4c466584daecfa1da3f07994f8a3f5a43bf752ab` 重放 R211–R739 和 R1011–R1510 **1029/1029**；严格 FC8 摘要修复树 `10f53e501d61f8d8a3502238044709ebd35cb396` 再重放不重叠 R1–R210 **210/210**，两者合计 1239 项，不能说是在最终 61525291 上又跑了旧 1510 全套。旧 Linux 25 门在历史基线和摘要修复树各为 **21 正常通过、3 正确拒绝、1 缺 Apple CF/IOKit 运行时阻塞**。见[可核查的分来源历史收据](history-final.json)。[旧四专项](historical-hardware-models.json)在原分支上回放：Gunyah 35、蓝牙217/7722断言、HiDPI 17/15,667,200 像素，独立 GPU host 门保留 1536 MiB；不是本次新增功能或设备跑分。

**合入结论：可合并源码、主机验证入口与上述工具识别版本。不可据此发布可刷系统或宣称完整移植了上游设备行为。** 若要放行硬件，应另行完成具有合法目标依赖的 Apple 链接/验证，按 FC 台架实际检查视频、GPU、睡眠、触控和显示；这些不是本请求的任何已完成结果。
