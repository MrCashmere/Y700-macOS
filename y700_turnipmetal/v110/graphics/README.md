# TM110：FC 编译器源码队列与分层回放

这是独立的 **shader 编译器** 源码候选，不是预编译插件、系统包或 FC GPU 硬件验收。它不会用 10-bit 表面替换 FC 显示输出，也不会把软件 Vulkan 结果当成硬件成绩。

## 固定来源与 FC 差异

- 官方 [1.1.0 对比 1.0.1](https://github.com/yzddmr6/TurnipMetal/compare/20f51840c8c2849e208c6e60def9065c5ec51d14...39d81f482b9b9487c342f113470ca6cd59a47a90)。从 Git **对象** 导出指定路径；不消费未跟踪文件、忽略文件或本地改动。
- 完整、同版本的 `compiler/`、`mesa/`、`backend/`、`tests/compiler/`、ABI 头、测试构建配方、pins、原作者声明与许可证。保留 FC 已用的编译并发上限、软件测试边界的无符号字节对齐修正、静态工具链的依赖设置，并把既有 `9001-fc-empty-work.patch` 放在上游完整 series 之后。**不对 1.0.1 原始检出直接覆盖文件，也不提升 FC 显示或安装版本。**
- 运行结束后 `graphics-result.json` 逐文件列出这 212 个导出/适配文件的 SHA-256；源自 yzddmr6 与贡献者的文件保留原标识，Mesa 源文件与补丁按其原许可，AetherMetal 等来源见导出的官方 `NOTICE`，另附 FC 的 LICENSE/NOTICE。
- FC 驱动输出（10-bit、异步呈现、压缩、双路扫描）不是这里的验收对象；本入口不生成完整 Metal 驱动。源码里有数值优化 ≠ Y700 图形性能有同等变化。

## 离线运行

提供已经检出的 [v1.1.0](https://github.com/yzddmr6/TurnipMetal/tree/39d81f482b9b9487c342f113470ca6cd59a47a90)、[前一固定图形提交](https://github.com/yzddmr6/TurnipMetal/tree/20f51840c8c2849e208c6e60def9065c5ec51d14) 和包含 [Mesa 固定提交](https://gitlab.freedesktop.org/mesa/mesa/-/commit/410402205e4a54f6b596f30afbfa48903b2a574b) 的本地 Git 仓库；在首次离线运行前须预取需要的 Git 对象（禁止联网补全；部分克隆缺少对象会明确失败）。输出目录须不存在。要求 Python 3.12+、Git、支持 `_Float16` 的 C++20 编译器和 UBSan。

```sh
python3 -B y700_turnipmetal/v110/graphics/run.py \
  --turnipmetal /path/to/turnipmetal-110 --previous /path/to/turnipmetal-101 \
  --mesa /path/to/mesa.git --out /tmp/fc-tm110-graphics
```

| 功能 | 已检查 | 未证明 |
|---|---|---|
| round、half/bfloat | 从两棵固定源树抽取真实 `roundAway` 函数，以及新版本的 bfloat 扩展/舍入、half/bfloat 求余函数体，编译到单通道 NIR 算子宿主模型；按位比较，包括符号零、非正规数、奇偶平局及特殊值。 | 不是执行 LLVM 前端、IR3 降低或设备舍入/flush-to-zero 行为 |
| 原子内存顺序和合法类型 | 从实际 `Translator::ordered`、`atomicCell` 运行时记录操作前后的 NIR fence、内存范围及内存模式；不接受设备 i8/i16 或工作组 i64。 | 不推断真实 GPU 缓存、线程间可见性或吞吐 |
| 纹理 sample 的尾参数 | 运行真实有界 `Operands`、最低 LOD 读取和普通 sample 尾段；区分片元/计算、显式 level/bias、缺失/零/非零可选 minLOD，仍拒绝缺失必需参数。 | 不含纹理采样、坐标/offset/纹素、gather/gradient 和 FC 屏幕 |
| Mesa/IR3 0060–0067 | 在固定 Mesa 的 **80 个**受影响原文件上按顺序实际应用 **64 个**补丁（含历史全序列和末尾 FC 9001）；产生 **83** 个有 SHA-256 结果的文件。 | 单纯应用不证明编译、优化正确、峰值内存或耗时提升 |
| 动态 memset、LLVM atomics、诊断和各式 texture/offset | 完整转译源码和上游测试模块同组导出。动态长度在这份实现中经 u32 转换，不能外推到任意 64 位长度。 | 上表的标量测试不验证 memset 写入、完整原子指令执行、插件错误日志等；用下一层真实软件流水线 |

本次 UBSan：round **128,780** 例，旧实现错误 **30,544**，新实现 **0**；bfloat 转型 **393,216**、bfloat 求余 **655,360**、half 求余 **655,360**，均 **0** 不匹配。原子顺序 **10**、类型/空间 **24**、旧/新纹理尾参数 **100** 个检查，旧代码有 **12** 个合法短签名被拒，新代码 **0**。种子固定；上亿像素、线程/GPU 并发或真实 Metal 状态不包含在这些计数内。

两次独立输出（一次用完全物化的 Mesa 仓库并禁止网络协议）得到相同 graphics-result.json：`0ac21140030ed3bf9c6c5aad2761b8a80bb4203f6334a54d678d0340cea8555c`。错误固定版本及已存在输出目录都被拒绝；见 [快速回放回执](source-evidence.json)。

## 真实 AIR → NIR → 软件 Vulkan（独立于快速回放）

可用完整 Mesa 对象、LLVM **21.1.8 静态开发环境**及其依赖在 Linux 上运行。此构建只链接 Linux 主机库，不需要 Apple SDK 或设备。本次实际完成两块主机库和两块 Mesa 库的源码构建；定向 11/11（2.353 秒），完整 225/225（103.728 秒），均无跳过。见[逐项用例及库摘要](air-evidence.json)。计时是本机运行时长，不是 Y700 性能；缺少依赖的其他主机不能据此标记自己的测试已完成。

```sh
python3 -B y700_turnipmetal/v110/graphics/lavapipe.py \
  --turnipmetal /path/to/turnipmetal-110 --mesa /path/to/mesa.git \
  --llvm /path/to/llvm-21 --out /tmp/fc-tm110-air --suite all
```

`focused` 只跑 11 个定向用例，`all` 运行完整发现的 225 个测试方法；失败、不完整、跳过不会写入 PASS。测试方法内部还有参数子例，不混入测试数量。真实 Adreno、Apple Metal 服务和面板显示仍需分别验证。

**真实旧/新前端对照。** 给上述命令增加 `--previous /path/to/turnipmetal-101`，可在完全相同的 1.1 Mesa/LLVM/lavapipe 上独立重新编译旧 AIR 前端，使差异不被 backend 版本混淆。[结果](paired-evidence.json)：旧版 `round.f32(-.25)` 得到正零；bfloat 运算得出了不同位模式；运行时长度 memset 被要求只能传常量；在 bias 后正确结束的老 AIR 纹理调用被拒。四项新版均通过。故意删除必需 bias 的第 5 项是反例，两版均通过“必须拒绝”的断言。这不是两份完整 GPU 系统的性能比较。

**同前端、只换 Mesa 的补充对照**（`--mesa-pair`，Linux）：从 1.1 的实际主机构建对象出发，只还原并重编 0060–0067 改动的六个编译单元；两组保留 FC9001 和同一软件 Vulkan。两个小算例分别在新/旧各 3 个独立进程运行，12 次输出均符合独立期望，且同一算例两种输出 NIR 的 SHA-256 一致。fence 算例编译时进程峰值增量（VmHWM）13,308→11,808 KiB，CPU 时间中位 33.43→38.70 ms；地址算例 6,492→6,212 KiB，CPU 中位 5.28→4.57 ms。计时包含 AIR 组装，没有固定机器负载；不能说普遍加速或外推到实机。见[逐次记录](mesa-evidence.json)。
