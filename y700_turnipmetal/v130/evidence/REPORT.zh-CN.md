# FC 1.3.0 配对迁移：验收与边界

**用途是审查这次源码合入，不是安装说明。** 实际被验证的是四个模块的 Linux 主机入口与指定输入。相同用例在多个工作树和 hosted CI 回放用于核对一致性，一律只计一次。设备从未接入，未构建/上传系统镜像，未创建发行或标签。

## 版本及实际改动

- Y700 之前的 main 为 `cf005115a2d38e364fbd815438f20564612f3bd7`；保留上一轮已审阅分支 `5910837720e40f71ca633b46d8f33f77fa05954b` 的帧诊断、触控意图和键盘几何。完整 1.3 功能提交为 [f741a888](https://github.com/MrCashmere/Y700-macOS/commit/f741a888714a7ef95f57732fb59de8008f67a6a6)。在跑旧 FC 颜色校验时额外找到两个过期摘要，因此实际受测的封板源码为 [98076ac9](https://github.com/MrCashmere/Y700-macOS/commit/98076ac9a1b3e7940827c85ddb5cd993c924cc3c)，Git tree `3206f54bd21ecc2ce2e578c43e415f556e9a91d3`。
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

改动前后分别触发 [首次 source CI](https://github.com/MrCashmere/Y700-macOS/actions/runs/53262978522) 和 [最终源码 98076ac9 的 source CI](https://github.com/MrCashmere/Y700-macOS/actions/runs/53263292931)。两个独立 runner 的准备、版本边界、板级、四组 sanitizer、上传均成功。分别实际取回 ZIP 检查内部记录，两个 ZIP 的 `rounds.jsonl` **逐字节相同**：583,480 字节，SHA-256 `5d41ed078d65d807b0a0aae00d57d50fb126b49d095de5dfed77a104e7a12413`。最新 artifact ID `18450854365`，ZIP SHA-256 `c98a4ed29aedfac25409347b06ecb57cb9dc4c334e84f8c1d68a5be923176faa`；前一 artifact `18450489864`，ZIP SHA-256 `9df035dce29d367e1a4d575d096d3b374efde0c96aa615cdc47c6ed42da8211b`。项目内保留[原始最终 CI 汇总](ci/verification.json)及各组 receipt，便于在线 artifact 过期后离线核对。

|分组|500 项原始行 SHA-256|
|---|---|
|gpu|`10e116c42facaf20155c8fea113cf444c91db95944b1f2769ad947619dbfc656`|
|display|`207b224dd4cd9e9a4ab95c54a8bd26736b94473d9e538b2152d887030b787aea`|
|peripherals|`035eeb79b8e09a7d20fff2f7c5b831de131afa6d50c273e955c6a469efb19821`|
|systems|`431fa1c26077be7dd51c550a510945b2d98d7026b5dd1d65f5223e68cf80074f`|

本地从封板提交重新执行正式 `lab.py stage`，完整 [stage.json](stage.json) SHA-256 为 `4c77870319e4fe8369e1b4333e51f5b3e8ea6db0386d31b3cec3fc7c0523bd6a`，与最终 hosted 内部收据完全一致，796 个已暂存源码摘要可逐个核对。两个功能提交的这批实际导出文件逐一相同，两行差异只在旧颜色 gate 的预期摘要。

两个 Linux 本地完整正式入口也从干净源码各自重新编译、四组逐号运行结束；不是拼接四份既有日志。[正式功能 f741 本地回放](local-source-replay.json) 和[更早内部集成树本地回放](local-integration-replay.json)所得 583,480 字节总索引及四组原始摘要均与两个 hosted run 完全一致。本地额外回放不重复计数。
