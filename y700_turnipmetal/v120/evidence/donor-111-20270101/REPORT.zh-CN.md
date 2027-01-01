# 从 Elden v1.1.1 借来的不是旧驱动：FC 诊断、触控与键盘独立适配

**决定：采用它的测试问题，不回退我方图形底座。** 这次改进可以由主机数据回答三个问题：某个“渲染耗时”是否配错了 GPU 通知、屏幕关闭时的原始 FC 触控帧能否构成合格双击意图、以及屏幕可用区突然缩短时键盘能否完整显示。不能由主机数据回答的是：物理 GPU 的模糊帧率有没有提高、双击会不会真正亮屏、以及 macOS 窗口交互的最终表现。

## 代码基准与范围

|对象|核对的提交或依据|决定|
|---|---|---|
|我方基线|[main cf005115](https://github.com/MrCashmere/Y700-macOS/commit/cf005115a2d38e364fbd815438f20564612f3bd7)，源码 1.2.0|独立分支，不改主版本、UniToolKit 发布包、main、tag 或 Release|
|供体正式版本|[v1.1.1-elden aa61f86](https://github.com/chenyuhao0628/legion-y700-gen4-macos/commit/aa61f86d97b9f74a8c6d532e2112c9f244a9d179)|触控边界与键盘布局可以借鉴，不整套移植|
|供体 main|[77a9785](https://github.com/chenyuhao0628/legion-y700-gen4-macos/commit/77a97852d7963410d3c16d8578391a104ed00389)；相对 [472f716](https://github.com/chenyuhao0628/legion-y700-gen4-macos/commit/472f716ea0d23f33dab997000d590eb0cd05a5b6) 共 95 个提交，正式 tag 后 4 个提交、14 个文件|这 4 项是文档、实验记录、工具包更新/打包，不是新的 GPU 内核修复。UniToolKit 交付树与 Elden 工具箱不同，不直拷脚本|
|图形来源|[S120 f54fbf6c](https://github.com/yzddmr6/onepluspad-2pro-macos/commit/f54fbf6c57a8a744725562eb211d82712d6c9869)、[G120 13d1782c](https://github.com/yzddmr6/TurnipMetal/commit/13d1782c909ceb9c2be45ab45d6e3fd8f5826193)|原 v1.2.0 S120/G120 与 Mesa 固定提交保留；无 kernel、GPU 编译器、面板/电源参数修改|
|本次源码|[c56a3828](https://github.com/MrCashmere/Y700-macOS/commit/c56a38286887e5cbe880cfbe7353e81c69ef4682)，Git tree `925364775c8a74f4df03cbfa8355335e2a1b967b`|远端提交与先行本地源码提交 `0560a37d0703e259e0481e76ce98f0e9da3b4713` 的树逐字节相同；后继只封存证据|

## 性能：可比的数据先于优化

[供体 #107](https://github.com/chenyuhao0628/legion-y700-gen4-macos/issues/107) 报告另一台 TB322FC 在 165 Hz 下，大窗口纯色拖动约 112–113 FPS、开启大面积背景模糊后约 52–53；另报小窗 123–127、大窗 114–116、大窗去阴影 123。它是好的实验题目，但这些数字**不是本分支实测**，也不足以区分 GPU、合成器、带宽和显示节拍。

- **明确可复现的错误一：跨代栅栏配错。** 原 C 分析器总是挑 shown 之前最新同号 GPU 提交。若显示端已确认旧栅栏完成、随后编号又复用，就能把后一代计入前一帧。现用可靠的 fence-done 观测封住提交查找范围，同号下一代开始后不借用其退休通知。另一个场景是 GPU 轮询/IRQ 在 shown 之后才报告完成：通知仍被统计，但不当作 shown 前已观察到的渲染耗时。样例：提交 2 ms、显示 10 ms、通知 13 ms，旧结果 11 ms；新结果渲染样本数为 0，另报一次迟到。这里没有声称 GPU 在何时真实完工。
- **错误二：缺失/不一致的时钟继续算。** 旧 CLI 直接用显示环的分子分母，并在缺失时回退到另一环甚至 1:1，得到外表正常的结果。现允许等值比（如 1250/24 与 625/12），拒绝不相等或零分子/零分母、空文件、不合法刷新率。若只有显示记录，可以明确传 `-` 表示 GPU 环缺失，而不是用错误文件顶替。即使比值相同，也须由采样者确认来自同一开机、同一采样窗口。
- **把几种频率拆开。** 现在分别报告提交、编程、shown，以及活跃硬件 vsync 的相邻间隔。序号跳跃、重复或倒退不被当成一个很长的帧；已停止的 vsync 不与重启后的样本拼接。计数回卷单独覆盖。没有轨迹就不输出一个“测得的刷新率”。
- **新增用户入口**：[frame-profile 用法与样例](../../framestudy/README.zh-CN.md)。消费正式 C CLI 的摘要，要求主板/系统与图形构建、窗口尺寸、刷新率、缩放、交互以及期望采样时长一致。显示环截断、不同显示器或不同窗口几何会被拒绝；显示时间窗相差 25% 以上亦拒绝。输出含两份内容摘要、shown 事件速率之差和 p95 帧间隔之差。数据仍是描述性证据，不能据此推断瓶颈已消失。

关键实现：[FrameTraceAnalyze.h](../../../../y700-macos/userland/bench/FrameTraceAnalyze.h)、[erhai-bench.c](../../../../y700-macos/userland/bench/erhai-bench.c)、[compare.py](../../framestudy/compare.py)。

## 触控：移植判定方法，不移植唤醒副作用

供体[手势/触控补丁](https://github.com/chenyuhao0628/legion-y700-gen4-macos/blob/aa61f86d97b9f74a8c6d532e2112c9f244a9d179/patches/v1.1.0-elden/03-touch-pen-vkbd.patch) 将识别和暗屏总线、系统电源通知相连；其[原测试](https://github.com/chenyuhao0628/legion-y700-gen4-macos/blob/aa61f86d97b9f74a8c6d532e2112c9f244a9d179/tests/test_elden_double_tap.py) 分别提取 v1.0.0/v1.1.0 板补丁中的识别器在 CPU 上执行。本轮也实际跑过这两套供体控制组，见 [donor-touch.txt](donor-touch.txt)。

我方原有 NT36536 校验、两种坐标格式及 FC 1904×3040 边界，无须替换芯片协议。新增 [DoubleTapIntent.h](../../../../y700_touch_dma/DoubleTapIntent.h)：只消费校验通过的报告、单调时间和七项显式资格，默认 false。使用合格空帧建立新会话，拒绝多指、笔冲突、异常包、旧 MOVE、资格/时间跳变。成功仅产生布尔意图；没有启用 IRQ、让总线常驻、触发电源回调、模拟输入或写入设备。时间/距离阈值是主机验证契约，不是测得的硬件最优值；没有宣称已实现双击亮屏。独立执行入口和条件见[触控说明](../../../../y700_touch_dma/README.md)；[268 场景回执](touch-results.txt)。

## 键盘：短屏和屏幕切换可直接改，焦点策略不宜照搬

供体 [WingGeometry.swift](https://github.com/chenyuhao0628/legion-y700-gen4-macos/blob/aa61f86d97b9f74a8c6d532e2112c9f244a9d179/tools/EldenKeyboard/WingGeometry.swift) 的可取之处是宽、高都要有界。我们原来的 `layout` 只限制宽：例如 1920×240 点可用区曾算出约 1260×422 的面板。现用实际被 AppKit 适配层调用的 [geometry.h](../../../../Y700Keyboard/geometry.h) 做双轴约束；拖动时屏幕变小不再以反向的上下界夹取坐标。如果连 480×198 点的面板都放不下，则不显示残缺布局，走现有恢复路径。**没有改变焦点策略、辅助功能授权、键码或输入法**。保留单面板；不把供体的全局焦点探测或分体布局混入。额外 [196 个几何场景](geometry-results.txt) 与[原 63 键映射](keymap-results.txt)通过；不等于已经链接/运行 macOS AppKit 应用。

## 本轮不引入的东西

- 供体可声明的键盘布局/主题包值得后续设计只读 schema，但其安装、升级、运行约定与 UniToolKit 不同；此次不导入插件执行器，也不借用对方旧版 payload。
- AirPlay 的一般格式/服务发现互操作必须用有授权的两端和普通媒体验证；工具文件被纳入一个上游包并不证明我方实现兼容。没有导入供体脚本、没有媒体格式或接收器功能声明。
- 不降低温控/唤醒保护；不复制旧 GPU/显示栈、不动时钟/带宽参数，不把替换 shader 当作经测量的优化。没有动系统身份、安全启动、签名、锁屏、认证、DRM、标定、固件或个人数据。
- 工具配对是本轮最应立即使用的变化；若要继续图形性能优化，先在同台有授权的机器采集多组匹配 A/B 环及温度/供电条件，之后才看是否有可重现的瓶颈。无设备的本轮不猜实际涨幅。

## 数量、原始记录与边界

|编号|实测范围|结果|
|---|---|---|
|R1011–1110|5 种围栏生命周期 × 5 种退休范围 × IRQ/轮询 × 复制/翻页|100/100；与冻结的 cf005115 直接运行对照，24 个输入暴露旧归因差异，不是 24 个不同缺陷|
|R1111–1210|五种刷新率、活动/跳序/重复/回卷与三类显示事件及无显示|100/100；区分硬件时钟观测与合成器输出|
|R1211–1310|5 类双环时间基准、5 个工作负载与 4 个刷新率|100/100；60 个输入旧程序错误接受，新程序拒绝|
|R1311–1410|部分/满环/单绕/多绕/空槽、多种 shown/提交/vsync 事件与时序|100/100|
|R1411–1510|5 种可比/不可比条件 × 5 组效果方向 × 4 种事件混合；实际走 lab.py 子命令|100/100，包括正确拒绝；不是在物理屏幕上模拟 blur|

[500 行机器索引](rounds.jsonl)逐例列出输入、摘要、期望、实际、是否符合预期以及适用时的旧版观察。另有[编译器和源文件收据](receipt.json)、[13 项 CLI 参数/文件检查](cli-edge-results.json)以及[旧门复跑收据](old-gates.json)。首次独立源码树和远端 `c56a3828` 读回后各实跑 500 场景，两个 JSONL **逐字相同**：213,774 字节，SHA-256 `3f47fa80476e8c50de9892bca8fea4afd314123857a9d570bed016713c08b843`。两个二进制（冻结旧版、候选）都由 GCC 以 ASan＋UBSan 编译；LSan 开启后因环境 ptrace 限制中止，[错误单列](lsan-environment.txt)，不得解读成泄漏检查通过。

**历史首批复跑**：同树候选 R211–310、R311–510、R511–739 共 529 个不重复场景通过；R319–338 属其中 20 个，未重复计数。原始 C 帧测试和 UniToolKit 60/60 通过；Gunyah 35/35 主机通过。固定 S120/G120 的 GPU 主机门验证 160 组策略、49 种呈现分类、32 个握手、18 份环记录/6038 次合成提交，生成 7 个主机对象和 5 个未链接 ARM64e 对象，不能代表 Apple 目标链接/物理设备。其他旧案例不能凭去年的 CI 记录记成本次通过。

**发布/隐私/许可**：只新增独立源码/测试/证据分支；不发布、不更新主线或标签。GPU/显示分析和触控原文件沿用 BSD-2-Clause-Patent；键盘遵循目录 MIT，独立比较与审计工具保留项目 LicenseRef-MITNC-1.1。未导入对方私有文件、框架、运行日志或二进制，已存的数据是合成计数、合成坐标测试结果和编译证据。首个源码提交没有自动 push workflow run；现有工作流白名单不含该独立分支，未改 CI 或触发手动工作流。

### 补充门：增加证据，不再改源码

- 用已验证的 Debian LLVM/Clang 21.1.8，以项目的 `-target arm64-apple-macos13 -O2 -Wall -Wextra -Werror -Wno-unused-parameter -fno-objc-arc -c` 编译真实 `Y700Keyboard/Keyboard.m`，生成 **Mach-O ARM64 OBJECT**，不是应用包。[对象头与摘要](keyboard-target.txt)；不签名、不链接、不启动。
- 候选蓝牙 16 门（包含应当拒绝的旧/变异对照）实际运行；217 个随机地址场景共 7,722 项检查，旧基线差异 890 项，候选 0 项。不是 217 次真实连接。HiDPI 同样重新执行：17 个 FC8 场景、15,667,200 个参考像素，保留热插拔/选择路线与候选重试语义；不是实机外屏扫描证明。

对应实际模块回执：[Bluetooth](bluetooth.json) · [HiDPI](hidpi.json) · [GPU host](gpu.json)。三者都是合成或源码证据，不增加 500 主场景的计数。

## 评审后追加：设备摘要相同，并不能证明两次采样独立

实际把两个不同 ID、分别标为“纯色”和“模糊”的描述文件指向**同一个摘要**，再指向其**逐字副本**，首轮实现两次都返回了“差值 0”。最终功能源码为 [6e8f9199](https://github.com/MrCashmere/Y700-macOS/commit/6e8f9199a3ac5f2be2d7653a97f85be7b24bb401)，Git tree `f864aa61e4337f04f77f0c7d0020942a47ab0f73`。设备标签遇到相同摘要现在退出 2，结论是**无法仅凭这两份输入确认独立采样**，不是指控数据伪造。显式合成相等对照仍然允许；不同摘要哈希也不自行证明两次测量独立。新的输出还明确说明：`shown_event_hz` 只覆盖第一个至最后一个 shown，不包括两端以外的停顿；要算完整工作负载吞吐，需要原始采样边界和独立的交互起止时间。

- [7 个独立来源对照](provenance-7.json)由公开 `lab.py frame-profile` 入口实际验证，包括两个旧版错误接受的示例、两种合成正对照、不同聚合值与仅通知差异。全是构造数据，均非实机记录。
- 在准确的 `6e8f9199` 远端源码再次编译并执行原 500 个场景，**500/500，逐字节与前两次相同**。保留首封 [receipt.json](receipt.json)；新 [receipt-final-source.json](receipt-final-source.json) 记录新摘要比较器的文件 SHA 与准确受测提交，共用可独立校验的 [500 行索引](rounds.jsonl)，不把结果冒充成新增 500 种场景。[UniToolKit](toolkit-final-source.json) 在此准确 SHA 的干净副本另跑 60/60。
- 从首封证据 `ca89e469` 到最终功能提交，源码改动仅 [compare.py](../../framestudy/compare.py)、[test_provenance.py](../../framestudy/test_provenance.py) 和其[说明](../../framestudy/README.zh-CN.md)三条路径。早先受测的触控、键盘、C 帧分析、S/G shim、历史门或 UniToolKit 源文件没有变化；旧门仍注明实际受测版本，不冒充在新工作树重复执行。

**旧编号复跑进展（同一核心源码树）**：上述首批 529 项之外，原脚本 R1–10、R11–110、R111–210 已分别完成；因此旧编号 **R1–739 已实际通过 739/739**，从未重算受影响的 R319–338。旧 Linux scoped gate 为 21 项普通通过、3 项正确拒绝、1 项 Apple CF/IOKit 框架不可运行，另有 CandidateStatus 7/7。真正的 AIR 软件 Vulkan 271 项是否通过，须以独立运行收据为准，单有 Mesa 编译或旧 CI 绿灯不作替代。
