<!-- SPDX-License-Identifier: LicenseRef-MITNC-1.0 -->
# TurnipMetal 1.1.0：国行 TB322FC 实验源码分支

**结论：可以按模块迁移，不应把 OnePlus 的两个 tag 当成 FC 的整套驱动。** 本分支交付可复验的源码生成、主机行为回放和拒绝错误配对的检查；不交付系统包。没有接平板，没有改动主分支、打标签或发 Release。

[完整上游评估及六 SKU 矩阵](AUDIT.md) · [136 个提交、375 个变化路径](delta_inventory.json) · [图形编译器](graphics/README.md) · [颜色与用户态图形配对](formats/README.md) · [DP 链路](peripheral/README.md) · [Type-C 电源](board/README.md) · [蓝牙](radio/README.md) · [输入数字增益](media/README.md) · [Wi-Fi 计数](wifi/README.md) · [UFS 完成](storage/README.md) · [可选按键方向](timing/README.md) · [独立 CI](ci/README.md)

[R311–510：时间戳零帧率修复、资源代次与 200 项跨模块复验](AUDIT_510.zh-CN.md) · [机器收据与逐轮证据](evidence/audit510/summary.json)

[R211–310：FC ADSP/RPMh 接口、撤销失败回归与 310 轮复验](AUDIT_310.zh-CN.md) • [机器收据与原始离线记录](evidence/audit310/summary.json)

## 从源码路径看这次合了什么

| 领域 | 实际变更 | 差分证据 | 不能推出什么 |
|---|---|---|---|
| 帧完成时间与光标隐藏 | 把系统端 `3d34a5da`、`b8dd03fd` 的语义移植到最终生成的 FC `dp/Internal.cpp` **及**外显 `NativeGopDisplay.cpp`。ABI2 从有效的各自 VBL 边沿采样连续时钟；关屏、新显示器代际清旧时间。外屏用自己的定时边沿，不冒用内屏 IRQ；ABI1 仍读旧字段。清队列只处理已取消项，保留 FC 光标合并、排队退役、唤醒与外屏排空。| 两路×两个 ABI×前后版本，编译四个真实成员函数并配合上/下电与热插拔片段。新 490/490；旧在相同 490 项上有 153 项不符。内屏旧 ABI1/2 分别 36/40，外屏 36/41；各自新版为 0。| family 和时钟由主机模拟；不是 XNU 上的 FrameInfo 日志，也不证明任一用户的灰屏原因。|
| DP AUX | 仅将瞬态读失败交由有界重试，保留 FC 速率、lane 数、插拔代际、DSC 与模式恢复；不引入 OnePlus 的板级选择。| 195 场景、1,920 项断言：旧 459 项不符、新 0。完整 D0、EDID/AUX stress、D6 模式交接各自独立运行；模式数量、像素时钟、首选项均按 FC 核验。| 未接显示器，不能宣称解决 4K/HBR3 的电气稳定性。|
| 编译器 / Mesa | v1.1 编译器源码 cohort 保留 FC 的并发限制、字节处理及补丁 9001。覆盖新的原子语义、half/bfloat、舍入、纹理参数；64 个补丁在正式 Mesa 基址受影响的实际文件上顺序应用。| round 128,780 例，旧 30,544 错，新 0；bfloat 转换 393,216、两类余数各 655,360，均为 0 错。原子及 LOD 另有 134 项。| 上述为生产代码片段的宿主数值/控制回放，补丁可应用也不是 GPU 性能。完整软件栈的单独结果见图形子文档。|
| 10-bit 与异步提交 | 双 VIG 和 DP DMA 的 FC 格式写入/回读与新组合器 `&BGA` 的 UBWC 像素含义不一致。保留原始 1.1 source 对照；可显式导出 **FC8 兼容用户态树**，整组保留验证过的 8-bit/原呈现语义，不混搭两笔相互依赖的异步/10-bit 改动。| 相同 400 种组合，混配内/外屏各出现 200 个不符；所选 FC8 各 0，并复跑 90,000 范围、53 绑定、1,784 描述符和 memoryless 池。| 不能把 FC8 标为已支持 10-bit HDR、完整异步呈现或 RealityKit。|
| Type-C 角色 | 修复 UCSI 在**对外供电**时错误地按受电端合同解析。实际 FC 两个端口路径和电源属性同时复验；不添加改变充电电压/电流的路径。| 两端口、两个 UCSI 版本等共 24 场景，旧 24/632 不符，新 0/632，旧 TM100 电源 7 组回归通过。| 不代表 PD 快充协商功率或温升已经实测。|
| 蓝牙直接扫描 | FC 的 H4 命令现在收到控制器匹配回复后才更新扫描状态；避免直接扫描命令挂起时忙循环，保留唤醒与 FC 原 credit 规则。| 真实 shim 198 场景、3,134 项，旧 1,136→新 0；真实 worker 判定另 8 场景/72 项，旧 24→新 0。 | 没有连接控制器、没有测试真实广播/功耗。|
| 输入数字增益 | FC 已公布 −36 至 0 dB，实际 `CapturePipeline::popLocked` 却用线性百分比缩放；改用原有的 dB 曲线与边界。| 合成 PCM16 全值域×101 档和 FIFO/控制回放，旧 6,486,227 处不符，新 0/6,619,854，另有四个输入漂移反例。| 不录音、不改权限、不增加采集来源；未测真实麦克风。|
| 真实软件图形链 | 用 LLVM 21.1.8、公开 Mesa 源码、FC 9001 和完整补丁顺序编译 Linux 编译器插件、IR3 与软件 Vulkan 驱动。| [225/225 无跳过，另 11/11 定向](graphics/air-evidence.json)。同一个软件后端只换真实 AIR 前端，符号零、bfloat、动态 memset 和短 LOD：旧 4 项失败、新 4 项通过；缺必需 bias 的反例两边都拒绝。| 软件 Vulkan 不等于 Y700 Adreno GPU；不能推断 Metal 或游戏实际运行。|
| Wi-Fi 带宽统计 | FC RX/TX 的数据面计数和读取窗口同时改为 64 位。避免累计跨 4 GiB 时截断，并拒绝倒退时间污染基线；发生复位时重新建窗。 | 34 项旧 15 不符、新 0，另有 80,000 个宽运算参照以及 240,000 次独立窗口状态/并发判断，全过。| 不改变无线认证、扫描策略、AWDL 或吞吐。|
| UFS 完成通知 | 在 FC 原有 IRQ 锁内登记完成/睡眠意图，锁外睡眠；没有可用工作线程时走已有回调路径。保留超时前收割和资源租约，不设新固定高优先级。 | 512 次确定性完成，4 线程 × 5,000 轮共 15,000 回调不重不漏。新调度器 50 场景/231 项全通过，旧回退对照 50/250 也通过；未虚构旧版丢数据。| 全是内存模型，不读写硬盘、不启用 WriteBooster、不宣称延迟或存储速度改善。|
| 方向音量键 | 仅实验 profile 可选方向，FC 原机械方向与上游不同，默认固定模式不查姿态；按住跨旋转不换键。 | 7,024,640 个三事件序列，63,222,033 断言；对新增可选行为旧 2,990,912 不匹配，新 0。固定模式相对旧行为 0 差异；原 65,536 PMIC 样本保留。 | 未测机械键方向，未引入新的转屏 daemon、截图组合或显示档位。|
| 独立版本查询 | UniToolKit 显式 `candidate-status --version 1.1.0` 标识为部分实验源码，拒绝把旧报告作为 1.1 验证。| 6 个只读 CLI 测试（含旧默认与拒绝错误报告）。| 不是新安装包版本。|

**历史源码入口。** 1.1 是显式选择的源码命名空间（`lab.py --tm110`），当时默认源码为 1.0.1 / TM100；现主线源码和 UniToolKit 均标识为 **1.2.0**，TM120 是默认源码入口。历史包匹配保持 **0.17.1 / TM03**。未证明 FU、任一个 SKU 的目标运行、Apple framework 观察、睡眠恢复时序、硬件 GPU/USB/显示吞吐或保留用户数据的安装。连通过 490/490 的时间更改也不能证明真机一定有正确的中断。每一层明确列出剩余依赖，不把旧 161/161 CI 转记到新提交。

## 固定输入（用本地干净 checkout 或 Git 对象）

| 变量 | 项目 | 精确 revision |
|---|---|---|
| `S101` | [OnePlus 系统](https://github.com/yzddmr6/onepluspad-2pro-macos) | `c19de4b5e850b762a1ce3d471b4d2b8133ddfad8` |
| `S110` | 同上，正式 v1.1.0 | `7e6ee045c7da64aacc8f24fb7ec8e6a7ea2e34e0` |
| `G101` | [TurnipMetal](https://github.com/yzddmr6/TurnipMetal) | `20f51840c8c2849e208c6e60def9065c5ec51d14` |
| `G110` | 同上，正式 v1.1.0 | `39d81f482b9b9487c342f113470ca6cd59a47a90` |
| `LEGACY` | OnePlus v0.15.0 板级源输入 | `c5dee36fa8637bc6b558168fc0609f5ae8750547` |
| `ELDEN` | [同板旧基线](https://github.com/chenyuhao0628/legion-y700-gen4-macos) | `7852d821cf7c3cbd8ce0e70f8d89fdf22c5aaf76` |
| `MESA` | [Mesa](https://gitlab.freedesktop.org/mesa/mesa) | `410402205e4a54f6b596f30afbfa48903b2a574b` |

`S110`、`G110` 的本地对象须含各自旧基线到当前的整段历史，不是只有 tag 树的深度 1 检出。入口不下载依赖；完整性不符、缺对象、输出目录已存在、子测试非零、可恢复 sanitizer 报告均不算通过。归档仅导出已选公开源，保留各自许可证、NOTICE 和原作者，不能用本分支的许可覆盖第三方。

## 一条命令复验并得到源树和机器报告

Python 3.12、Git、支持 C/C++20 与 ASan/UBSan 的宿主编译器。以下是 Linux GCC 例；在 Darwin 用实际可用的 Clang。所有输入变量指向上表的本地路径，`OUT` 指向源码库外**不存在**的目录。

```sh
export CXX=g++ Y700_HOST_CXX=g++ Y700_HOST_CC=gcc
python3 -B y700_turnipmetal/lab.py --tm110 all \
  --system101 "$S101" --system110 "$S110" --graphics101 "$G101" \
  --graphics110 "$G110" --legacy "$LEGACY" --elden "$ELDEN" --mesa "$MESA" --out "$OUT"
PYTHONPATH=UniToolKit python3 -B -m unitoolkit candidate-status --version 1.1.0 --json
(cd UniToolKit && python3 -B -m unittest -q test_unitoolkit.CandidateStatusTests)
```

- `$OUT/verification.json` 及同目录日志区分 PASS、预期拒绝、BLOCKED。显示生产树在 `display/`，编译器 cohort 在 `graphics/`，FC8 兼容层在 `fc8-user-driver/`，FC 电源源码在 `power/`，蓝牙和音频各有自己的生成树。对同一份新生成显示树再跑六组历史面板、DP、光标、色彩、band、blank/wake 回归；将运行的过程中产生的测试文件留在临时副本，不改交付树。
- Linux 不能运行 Apple CF/IOKit 的 panel-frame-personalities fixture，报告显式为 BLOCKED 而非跳过后计为 PASS。本轮 Linux 受 ptrace 限制时使用 `ASAN_OPTIONS=detect_leaks=0`，保留地址/未定义行为检查；未因此验证泄漏。
- 完整 225 项的长构建单独调用 `--tm110 air`，需额外提供合法的 LLVM 21.1.8 开发工具与完整 Mesa 公共源；轻量 `all` 不会假装为你重新运行这组。详见 [AIR 复现入口](graphics/README.md)。
- 单独运行 `--tm110 audit|display|graphics|formats|power|bluetooth|audio-gain|wifi|storage|orientation|air --help` 可拆复。舍入对照、10-bit 拒绝、选用 FC8 是不同的 gate，不能用一个结果替另一个签字。

## 已封存的证据

[首阶段机器收据](evidence/phase-1.json)固定在独立远端 `bcff487` 的精确源码树：14 项通过（含必须拒绝的一项），另 1 项 Apple framework 无运行条件。[第二阶段机器收据](evidence/phase-2.json)固定在 `e05ff6d`：新增 Wi-Fi、UFS、方向输入，共 17 项通过（含明确拒绝）、1 项 Apple framework 无环境；6 个只读工具用例另列。测试来自独立云电脑，GitHub Actions 没有启用，也未上传安装包。分支的 Linux CI 同时核对宏观 lane 名单、12 个真实原生测试入口、每份日志 SHA 与 6 个 UniToolKit 行为测试。旧 161 个注册项经过独立盘点，未把历史成功状态充当本分支的宿主 CI。

**历史 v2 可独立核验收据。** [报告及所有 17 份宿主文本日志](evidence/full-v2/)绑定的是实际 GitHub 提交 `9fce7806e2173846bd45ea9474f61ee0dbbd1893` 与完整树 `42dd356c70d4e4e65a720ab68e3d5651cb498276`，不是后续仅增补证据的提交。它覆盖所有被跟踪的下游源（包括共享目录），测试前后须为同一个干净检出。17 PASS / 1 BLOCKED，实用工具链见报告；不重用旧格式收据。本仓库没有启用 GitHub Actions。取完整分支历史后可离线运行：

```sh
python3 -B y700_turnipmetal/v110/ci/host.py receipt \
  --report y700_turnipmetal/v110/evidence/full-v2/verification.json \
  --expect-commit 9fce7806e2173846bd45ea9474f61ee0dbbd1893 \
  --expect-tree 42dd356c70d4e4e65a720ab68e3d5651cb498276
```

实际文件负例：不给期望身份、换提交、换树、拿旧收据、让假收据与期望一起改成错误 commit→tree 组合、缺日志，六项均拒绝。成功核验意味着来源与日志相符，不代替新源码或设备上的运行。

## 第三阶段：可复验的新增实验，不提升默认能力

| 领域 | 此轮实际源码出口 | 离线验收与还不能做的事 |
|---|---|---|
| 10-bit 条件配对 | [formats10](formats10/README.md)：从真实的新生产者谓词、FC 各自内外管线写入、匹配与回读逻辑生成 host-only 条件配对。由明确的模拟面身份/世代/编码票据选择 8/10-bit，缺证据即拒绝。| 407,513 断言（405,504 实际转换、936 stride/填充），36 双路迁移，188 拒绝，旧72/148失配→0/0，两种误编译条件均拒绝。实际 IOSurface/GpuFrame/DP Present 无可信 per-surface 色深来源；`--require-target` 返回 3，不输出目标树。FC8 不变，不代表 HDR、真实 UBWC 字节或链路 10-bpc。 |
| 异步呈现 | [async](async_present/README.md)：从精确的 pre-10-bit 用户态完整 cohort 导出实验源，按 `ade33df` 生成三处生产文件并保留 conformance case；修复 direct scheduled event 未标记而走同步路径。 | 12,252 断言、两实际源变异拒绝，另原 Retirement 20×3,000。延迟 executor 旧 1,000 丢→0；上游 direct-event 同步1→FC0。eager执行仍丢64，Apple 基类 nonvirtual dispatch、同 executor 同步等待重入均保留阻断，不能宣称严格 commit 后回调。要求 target 返回 3，无输出树。 |
| Wi-Fi connected scan | [wifi_scan](wifi_scan/README.md)：在上一门实际 64-bit FC 导出树上修改普通扫描生命周期。关联态不在周期任务再离开频道，保留低信号及显式请求路径，首个匹配终止事件记账并抑制已取消结果。 | 同365判断旧10→新0、四个实际输入漂移拒绝。无射频/网络/连接凭据操作。跨 scanId 再使用的更旧事件缺代际证据，Apple IO80211/实际连接、扫描耗时仍未验证。 |
| 内屏刷新拒绝 | [refresh](refresh/README.md)：在实际 FC 双 DSI 生成事务中，仅针对 readback 已知失配、有充分时钟/flush/双计数证据的失败选择一次重新锁存旧已公布模式。 | 168 场景、1,848 断言旧144→0，旧/新各11组原回归通过。60/90/120/165Hz 默认不变，未知/未确认状态不增加盲写，保留 panel/DP vote 与 IOMFB 公布顺序。不采用 30Hz 输入策略、睡眠提前确认，不宣布144Hz默认、实机延迟或视觉改善。 |
| HazardTable | [hazard](hazard/README.md)：已在 FC8 cohort 的 `c4e3848` 借用查找改动未重复改；补实际生成头的原生旧新配对回归。 | 同一 12 个参考场景与每版 1,884,172 条并发表断言全过。C++ raw-pointer stand-in 不能替真实 ObjC++ ARC retain 测量或 GPU 帧速。 |

`--tm110 all` 将五门纳入同一只读离线源验证入口。10-bit/异步各加一个必拒绝的 target 门；拒绝却生成目标树也判失败。FC8、原 display 及历史回归仍分别执行；不拿实验模拟替代默认。用 `--tm110 formats10|async|wifi-scan|refresh|hazard --help` 查单项入口。五个模块分别在重置前完成回放、云环境恢复后从固定公共输入复现再次通过；独立提交只代表对应单项结果，整体新树以其后精确绑定的 v3 收据为准。

### 第三阶段当前 v3 精确收据

完整重新执行 [v3 收据和全部 24 个原始宿主日志](evidence/full-v3/)，测试来源是实际远端 `4734cd40311fb82e450e08d0b6e5c465d70de299`、完整 Git tree `f368410cf0160dbc19b125c9e71fd0f143e06d1c`；随后仅增补说明和原始证据。Linux x86_64/GCC14.2.0/Python3.12.16，196.678秒：**24 PASS（21普通+3必须拒绝）+1 Apple CF/IOKit 明确 BLOCKED**，UniToolKit 另6/6。ASan/UBSan 零诊断行，因 ptrace 关闭 LSan；没有验证内存泄漏、目标、实机或安装。精确 source stamp 49 文件，按**受测 Git 对象**逐项重算；完整 Git tree 仍覆盖所有共享目录。receipt 原始 SHA256 `399cb3aefba8fe8bbb8488848160ec19790dfc83217375afb1b44eb5e084e3db`。

```sh
python3 -B y700_turnipmetal/v110/ci/host.py receipt \
  --report y700_turnipmetal/v110/evidence/full-v3/verification.json \
  --expect-commit 4734cd40311fb82e450e08d0b6e5c465d70de299 \
  --expect-tree f368410cf0160dbc19b125c9e71fd0f143e06d1c
```

复验须保留完整下游 Git 历史及源对象（例如普通 full clone，而非浅/缺 blob 的 partial clone），以及七个精确外部输入。首次恢复后 partial clone 在旧 audio BASE 缺对象时正确中止，未当成测试通过；换为已准备完整历史的干净 checkout 后重新执行全部 25 个 gate。云环境重启丢失过未提交临时文件，后续五个模块源码已逐项重建、重验、分提交，现均保存在远端；本收据只证明恢复后新的实际完整源码，不冒用旧回执。

## 下一步的证据门槛

1. 想启用 10-bit：在上述条件回放之外，先获得可信 per-surface 生产者编码，核对真实压缩面、截图和外屏协商；异步须证明真实 Apple command buffer/CAMetalLayer commit 返回与 handler 调用的生命周期，包括 eager 和重入负例。仅同名格式或相同结构体不够。
2. 想宣布系统端完成：逐项核对 Wi-Fi 跨 scanId 代际、真实弱信号/显式扫描结果、输入守护进程、外设以及功耗/性能等，分别记录真实 FC 消费路径与负对照。供电状态模型不能替充电表；HCI 或通用参考测试不能替板级 transport。见 [AUDIT 的分类](AUDIT.md)。
3. 目标链接/实际运行所需的合法匹配 SDK/KDK 和目标平台、FC/FU 独立验证等尚不在这套主机证据中。保持 1536 MiB 既定预算，不凭上游峰值扩大，六个容量组合均不写“设备已通过”。

### Ten-round independent source check (TB322FC, host only)

From the **same clean checkout** and environment used to run `lab.py --tm110 all` with the seven pinned inputs:

```sh
python3 -B y700_turnipmetal/lab.py --tm110 selfcheck --stage /path/to/fresh-full-output --out /path/to/new-ten-round-output
```

The full receipt, Git commit/tree and complete lane logs must match. The additional gate recompiles five native FC roles against byte-pinned headers, runs five isolated semantic counterexamples, and extracts five other round results from the already verified full-suite logs. Round 1/2 compare the actual previous 1.1 FC bytes. Other historical FC/graphics references and deliberately incorrect semantic controls are separately labeled. No driver from a negative control is published. Host checks do not validate a device, Apple framework runtime, target link, installation, or display, Wi-Fi, storage, charging and GPU performance.

### Additional R11–R110 behavioral audit

Once `--tm110 all` has produced a fresh complete receipt for the current clean host checkout, run:

```sh
python3 -B -u y700_turnipmetal/lab.py --tm110 audit100 --stage "$FULL" --out "$AUDIT100"
```

This auxiliary Linux-only run exercises 100 individually numbered host risk hypotheses against generated FC or unchanged native FC source. It verifies the full report/logs and Git tree first, executes all five groups afresh, and records every result, compiler, source digest, independent comparison, and test boundary. Repeated large dependency contexts are content-addressed under `shared_context`. The two reproduced regressions concern legacy Wi-Fi PHY **reported** rate and the memoryless resource-pool next expiration; they do not certify actual link speeds or GPU performance. See the Chinese independent audit report. Default 1.0.1 and installation/target/hardware limits are unchanged.
