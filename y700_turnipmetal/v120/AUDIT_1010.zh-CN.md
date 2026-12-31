# TB322FC TurnipMetal 1.2.0 增量与 R511–R1010 核验

**结论：此分支是可复现的源码候选，不是新的可刷固件。** 已把官方 G120 编译器、用户态驱动、内核 ABI、Mesa 补丁作为同一来源组合导出，验证了 FC 编码器的一处实际错误，还修正了本轮新写的 DP 模式目录适配器。没有把所有 OnePlus 板级改动装进 Y700；也没有改变主线、默认 FC8、WindowServer 1536 MiB 或生产包版本。没有接触平板。

## 来源、基线与可追溯性

| 对象 | 固定版本 / 提交 | 如何使用 |
|---|---|---|
| [Y700 主线](https://github.com/MrCashmere/Y700-macOS/commit/a83b3305cf423da40218b8b834a399097057b7da) | a83b3305，原 Linux CI 绿 | 第一父提交；保留 Linux/ASan/LSan 与各项预期拒绝。 |
| [历史 510 分支](https://github.com/MrCashmere/Y700-macOS/commit/938c627c8bab2ae669014a12ae5d832a34c94458) | 938c627c | 独立候选合入历史修复/证据，不是把 510 计进本次 500。 |
| [S120](https://github.com/yzddmr6/onepluspad-2pro-macos/commit/f54fbf6c57a8a744725562eb211d82712d6c9869) | f54fbf6c，tree c670cbd5 | 最新正式 v1.2.0；与 S110 间 182 commits。按 Git 重命名检测计 917 文件，不合并重命名时为 960 个路径。 |
| [G120](https://github.com/yzddmr6/TurnipMetal/commit/13d1782c909ceb9c2be45ab45d6e3fd8f5826193) | 13d1782c，tree 689eaed0 | G110→G120 46 commits、114 路径。构建时检查 S120 锁文件确实指向此 G120，不接受各自的漂移 HEAD。 |
| Mesa + LLVM | Mesa 410402205e4a54f6b596f30afbfa48903b2a574b，tree 0bad5cab；LLVM 21.1.8 | 套用 G120 65 条公开补丁和 FC 空工作补丁 9001，共 66 条。校验源码与补丁顺序，真正构建编译器及软件 Vulkan 测试用库。 |
| [同板参考仓](https://github.com/chenyuhao0628/legion-y700-gen4-macos/commit/472f716ea0d23f33dab997000d590eb0cd05a5b6) | main 472f716e；v1.0.6-elden 剥离标签后 c9444c06 | 参考行为和差异；不借用安装程序、设备数据或已签名映像。 |

合并父链在 [399d6929](https://github.com/MrCashmere/Y700-macOS/commit/399d6929a0c1ee45d562bd61150c0d9baa6ba4e1)，使用当前 CI 的上下文保护；TM110 已登记的 35 个主机程序没有因为合入旧分支而退回。真机、Apple CF/IOKit 本机框架、macOS 目标链接、Adreno 扫描输出/性能属于不同证明层级。

## 改了什么，有哪些反例

1. **FC 视频编码。** [S120 的 2500f51](https://github.com/yzddmr6/onepluspad-2pro-macos/commit/2500f51477abe45dbc498c4dbd2ed2230e47d598) 指出 VT 同时给帧数和时长上限时应采用更短者。FC 的旧候选却只在没有帧数限制时换算时间。新逻辑接入真实 FC 的 `EncSettings::gopFrames` 路径，先在 64 位宽度内比较、再限制在固件支持的 600 帧以内，最后减掉关键帧本身。例：60 fps 同时限制 360 帧与 0.5 秒时，旧固件参数是 359，新值为 29。六种配置覆盖 AVC、HEVC、Main10、纵横方向和 VBR/CBR/CQ，原先 60 场景里有 **18 个真实旧源码反例**，候选全部通过；18 是同一缺陷的病例，不是 18 个 bug。未拿影片或实际编码器测画质。
2. **FC 外接显示契约。** 参考 [S120 的 7f75ffb](https://github.com/yzddmr6/onepluspad-2pro-macos/commit/7f75ffb)，新适配器把物理时序和逻辑桌面几何区分开。它只读取 FC 训练后的目录，不改变物理 DP 速率、MMIO、缩放管线或热插拔策略。必须有同代目录和明确可用的缩放路径，才答复额外逻辑模式。首版适配器漏拒绝“原生 ID 缺失、当前 ID 缺失、同 ID 指向两条时序”三种目录；5 种尺寸上以原 Git blob 52d7ac9 重编，均有 **3 个断言失败/配置**；修复后均拒绝。这是**本轮适配器自身**的缺陷，而非既有 Y700 量产显示问题。外接 HiDPI 尚未接上目标渲染器。
3. **G120 驻留集合。** [3216cda](https://github.com/yzddmr6/TurnipMetal/commit/3216cda065643789c550a25fe46504851831803c) 将每次提交的增删差异与已有成员分开。新 FC 核验在真实 `StagedSet` 上施加轨迹，分别维护“想要的集合”“已经提交”及“引用回调认为已驻留”的独立参考；核对重复增删、撤销、清空/恢复、满集合、跨代替换。对真实 portable 驱动的 hazard、retirement 和 pipeline variants 也分别执行原有函数。不推断 GPU 调度延时或内存跑分。
4. **编译器／Mesa。** 导出真实 `compiler/*.cpp`、C/C++ ABI、backend、kernel 与锁文件；移入 FC 的并行编译限制、显式无符号对齐和 9001；使用 Mesa lavapipe 解释软件 GPU，不是字符串匹配。测试覆盖余数、小商舍入、half/float nextafter、矩阵、tile、原子、跨模块函数签名（shader 类型匹配）、窄整数符号延伸等。G120 271 个有名字的测试相对 G110 的 225 个，224 个名字延续、47 个新名字、1 个旧名字不再出现。因此不能声称发明了 271 个新用例。
5. **工具与 CI。** UniToolKit 的 `candidate-status --version 1.2.0` 是只读查询；保留项目源码默认 1.0.1/TM100 和工具 0.17.2。完整新入口 `--tm120 bugs` 要求 LLVM、源码依据、确定的计数、无跳过；每条用例留名称、日志散列，汇总拒绝错树、漏号、重名、跳过或事后篡改。两条 hosted Linux 门独立运行，均不以关闭泄漏检测解决失败。

## 500 轮如何计数

| 范围 | 数量 | 判定 |
|---|---:|---|
| R511–574 | 64 | 源自本轮的 8 种驻留初态 × 8 种不同操作序列；以上三个独立集合／回调比较。 |
| R575–634 | 60 | 6 类真实 FC 编码配置 × 10 个属性组合／顺序。读取 HFI 实际输出，与独立期望值比较。 |
| R635–679 | 45 | 5 种训练模式 × 9 种身份、代数、缩放和插拔情况。判断返回的实际物理条目与逻辑尺寸，失败必须为空。 |
| R680–708 | 29 | 上游真实驱动的 4 个驻留、12 个访问依赖、9 个退役、4 个管线上下文函数。 |
| R709–724 | 16 | 上游 OSK 8 项策略及 8 项触键／HID 功能；不声称已替换 FC 键盘。 |
| R725–739 | 15 | 上游显示主机源中的时序、外接、图层、队列、游标等 15 个命名用例；不是面板实测。 |
| R740–1010 | 271 | 各执行一次固定 G120 源中实际定义的 unittest 方法；编译并装载 `compiler.so` 和 `gpu.so`（LLVM/Mesa 软件路径），用例不跳过。 |
| **总计** | **500** | **169 个本轮差分／边界情境 + 60 个原有命名原生函数 + 271 个既有命名编译器用例**。至少两个术语不能混用：500 个不同情境 ≠ 500 个新缺陷，也 ≠ 500 次完整系统启动。 |

## 哪些不应同步

- [同板 #91](https://github.com/chenyuhao0628/legion-y700-gen4-macos/pull/91) 已合入对方，支持双口角色区分，不能据此修改 FC 供电合同、提高限流、宣传快充；本轮保留 FC USB/充电、ADSP/RPMh、UFS 原路径，历史回归另报。[#94](https://github.com/chenyuhao0628/legion-y700-gen4-macos/pull/94) 已合入对方的 VIG2/VIG3 QSEED4 与可选 NV12，不能从对方显示管线直接推出 FC 外屏缩放已经工作。
- 同板 [#92 键盘](https://github.com/chenyuhao0628/legion-y700-gen4-macos/pull/92) 和 [#93 Wi-Fi](https://github.com/chenyuhao0628/legion-y700-gen4-macos/pull/93) 核验时仍开放，不能以对方 PR 代替本机行为证据。固定 S120 的 [蓝牙控制器应答修正](https://github.com/yzddmr6/onepluspad-2pro-macos/commit/9eb8d9f999ff92e6c82494307d40bd36a8766b13) 在生成的 FC1.1 蓝牙候选上 `git apply --check` 未通过，冲突在 `ErhaiBtHciShim.h`、`tests/hci_shim.cpp`；没有整段覆盖，保留 FC 扫描行为。下一步要把“待答/接受/拒绝”单独移植，并与会话关闭时接收队列残留一起验证。
- Gunyah 虚拟化、Apple SDK/KDK/CF/IOKit、10-bit/async 默认呈现、真实屏幕色彩和触控、刷新率切换、DP 协商、外设性能、FU 以及六容量组合均需各自的运行证据。此项不是许可、签名、引导或安装验证，不绕过任何门，不触碰设备。不要从报告推断锁 BL 安装、双系统、无损分区或可日用。

## 复现

先准备本仓完整候选历史、S120/G120 两个干净 checkout、包含上述 M 的 Mesa Git 仓库和 LLVM 21.1.8 的开发前缀。仅源码、公开许可依赖；无需拿个人备份、分区镜像或设备。工作输出目录必须全新且在所有源码树外。

```bash
python3 -Bu y700_turnipmetal/lab.py --tm120 bugs \
  --system /path/system120 --graphics /path/graphics120 --mesa /path/mesa \
  --llvm /path/llvm-21 --out /new-volume/tm120-proof
python3 -B UniToolKit/test_unitoolkit.py
```

只做源组合用 `stage`；只验证 229 个原生情境用 `native`；只编译／验证 271 个 AIR 情境用 `air`。完整 CI 依赖、隔离开关和构建环境见 [固定镜像 workflow](../../.github/workflows/tm120-source.yml) 与 [ci-linux.sh](ci-linux.sh)。原生测试使用 ASan/UBSan；正式 hosted 同时启用 LSan。本地容器因 LSan 不支持其跟踪环境而仅关闭本机泄漏检测，不当成 hosted LSan 证据。软件 Vulkan 的结果不是 ASan 覆盖所有上游 C++ 文件的证明。Git 源、Debian 镜像、LLVM 版本和 Python 主工具版本可固定重放；APT 的所有传递包未完整冻结到时间快照，编译路径也可影响调试信息。因此承诺的是行为可复核，不是跨机器产物逐字节相同。

## 许可和数据

源文件沿用原有 SPDX；所选 BSD-2-Clause-Patent、MIT 和 FC 各自的适用许可，`LICENSE`、`LICENSES` 和 `NOTICE` 随对应导出的源保留。没有发布 Apple/厂商固件、编解码内容、厂商身份凭据、用户资料、设备校准或系统镜像。本证据仅包含测试名、状态、日志散列以及合成输入反例。

## 测试设施问题也记账

- 首次专用云作业 [52921537671](https://github.com/MrCashmere/Y700-macOS/actions/runs/52921537671) 的 229 个原生场景在 ASan、UBSan、LSan 下均通过；随后 Mesa 配置明确报 `Program 'glslangValidator' not found or not executable`，所以这次**不是** 500 绿。下载归档 18311971218 核对 Meson 完整日志后，在签名 Debian 包中补齐 `glslang-tools`／`spirv-tools` 并把失败构建日志直接展示，不删除此前失败证据。归档复核器会拒绝这个不完整的 ZIP。
- 本地共享解释器的一次 R846（`test_out_of_loops_compile_as_fast_as_others`）出现 **0.88148 秒，不小于 0.31966 秒阈值**。原版 G120 全套先前完整通过过，但这并不能冲掉失败。预定三次独立进程诊断保留原断言和原双倍阈值：0.25927 < 0.64135、0.20834 < 0.72213、0.28900 < 0.67727。它们**不计入 500 轮**。据此把源码中所有三项 `time.process_time()` 基准预先标记，各自开新进程仅执行一次，避免其他用例留下的线程计入进程 CPU 时间；不声称已证明这次波动的唯一成因。芯片实机性能仍然未知。
- 旧回归的第一次本地尝试因历史部分克隆缺固定 Git 对象，在 FC 音量方向输入导出时停下，不是测试通过或设备故障。随后仅取公开历史源码／元数据，将 blob 按 Git 对象 ID 逐项验证，并在禁止 Git 网络时实际验证该目录可以完成导出，才继续回放。历史回归中的旧 probe 不充当本轮新增。

## 上游“通过”的口径，不能套给 FC

[上游 v1.2.0 Release](https://github.com/yzddmr6/TurnipMetal/releases/tag/v1.2.0) 写的是 Adreno 830 的 **371/372 项一致性测试**；剩余一项是**提交后才注册**的画面通知。5 次重复中有 2 次，各在 1,000 帧中漏掉 1 个通知。它不是“FC 面板实测丢帧”，也不是“每 1,000 帧固定丢 1 帧”。[Apple 的 MTLDrawable 接口](https://developer.apple.com/documentation/metal/mtldrawable) 用不同接口表达 drawable 身份、呈现及通知。应把「哪个 drawable／command buffer 何时 commit」「是否 present、呈现时刻是什么」「handler 何时注册、回调几次」分别放入验收记录；无独立扫描输出证据，不能从最后一项推出物理屏没画出来。上游 [notifications 主机项](https://github.com/yzddmr6/TurnipMetal/blob/13d1782c909ceb9c2be45ab45d6e3fd8f5826193/tests/host-tests.toml#L73-L79) 是 shared-event 辅助逻辑，并不是这个真实呈现回调测试。

[上游 tools/test](https://github.com/yzddmr6/TurnipMetal/blob/13d1782c909ceb9c2be45ab45d6e3fd8f5826193/tools/test) 可以在缺少依赖时报告 SKIP；[fake-kernel 套件](https://github.com/yzddmr6/TurnipMetal/blob/13d1782c909ceb9c2be45ab45d6e3fd8f5826193/tests/host-tests.toml#L7-L22) 对两个模拟内核程序显式设置 `detect_leaks=0`。这两点都不属于或替代本分支的 500 项正式结果。新门拒绝 271 个指定 AIR 方法被跳过；229 个原生场景在 hosted Linux 上要求 `detect_leaks=1:halt_on_error=1`。对未执行的其他上游程序不作“已通过 LSan”声明。

## 最终源码与云端凭证

- **实际被测试的源码**：[309dd83f986b0c1207eee6c57e1979c4c0ba0dbd](https://github.com/MrCashmere/Y700-macOS/commit/309dd83f986b0c1207eee6c57e1979c4c0ba0dbd)，Git tree `100a3943ba02c453b0954324d531aeaf30204f48`。本报告最后的文档提交只补充证据，不能冒充另一个已测源码版本。
- [正式 500 项 Linux 作业](https://github.com/MrCashmere/Y700-macOS/actions/runs/52922887347)：**500/500**。下载 [完整原始日志归档](https://github.com/MrCashmere/Y700-macOS/actions/runs/52922887347/artifacts/18312541914)（需要具有 GitHub 对应读取权限，172,720 字节）；独立校验 ZIP 的 SHA-256 为 `75aeebf8f29e7d910adff437ebfbc18b5752bf138032f76712ed8953f0c82bed`。复核了无重复编号／名称、500 份逐项日志摘要、两类旧版本反例、编译日志及实际限定的源码树。完整可读清单见 [rounds-511-1010.json.gz](evidence/rounds-511-1010.json.gz)；[汇总收据](evidence/hosted-receipt.json)。
- [同一 SHA 的旧 Linux 回归和 UniToolKit](https://github.com/MrCashmere/Y700-macOS/actions/runs/52922887337)：24 个可执行门通过（21 项正向、3 项必须拒绝的负向），UniToolKit **60/60**；35 个原生程序全部登记、28/28 个损坏收据对照被拒。Apple CF/IOKit 单列 BLOCKED；完整旧 Darwin 161 组没有运行。历史资格检查不能替代物理面板、GPU、触控或在位安装。
- 在加入三个计时项进程隔离前，独立云端 [eb068df 的 500 项](https://github.com/MrCashmere/Y700-macOS/actions/runs/52921972736) 也成功，归档 18312128922（172,560 字节，SHA-256 `82871536da81c74ac0587978b034b00cf47502d413b4a61ef5ad051c2b7b5d32`）经独立复核。它不是最新提交的凭证。两份正式归档中编译器与软件 Vulkan 测试库摘要均分别为 `0d7ebe87aef089b5429dfd9c8da58e300f75f5d1782a9cc591db2b0e69dda7c6`、`6a4d40a943a5c84ce5b25de367ab43608d06242fcb3397f32bd5d59f4de60d06`。

下载正式 ZIP 后可用 [独立校验器](evidence/check-hosted-zip.py) 重验：

```bash
python3 y700_turnipmetal/v120/evidence/check-hosted-zip.py \
  tm120-500-host-evidence.zip \
  309dd83f986b0c1207eee6c57e1979c4c0ba0dbd \
  100a3943ba02c453b0954324d531aeaf30204f48
```

### 同一源码的独立本机重放

最后以这一个干净 SHA 在另一套 Linux 环境从零构建并运行完整入口，新 **500/500**，本机 500 个名称、编号与状态均与官方归档一致，逐文件校验日志散列通过。包括重新隔离的 R846，未重试、未放宽阈值。见[本机摘要](evidence/local-receipt.json)。历史 **R1–R510** 也在相同源码树实际复跑，按照 10 + 100 + 100 + 100 + 200 五个区间，逐项验证编号、测试状态、源 SHA/树，且 200 条分项收据的原始文件摘要与清单一致；见[历史 510 项清单](evidence/historical-1-510.json.gz)。**新增 500 与历史 510 始终分列。** 两次主机成功不能替 Apple、Adreno 或平板硬件做验收。

这次只推独立候选与证据；没有合 main、没有创建标签或 Release，也没有构建、上传或刷写 9008 安装包。
