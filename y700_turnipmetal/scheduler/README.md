<!-- SPDX-License-Identifier: LicenseRef-MITNC-1.0 -->
# GPU 调度主机候选 v1

只在 macOS 主机的临时目录编译测试。使用 Python 3、Git、Apple Clang 和系统 Foundation，与现有 `test_texture.py` 使用同一套工具。默认读取仓库同级的 `turnip-upstream-015`、`turnip-comparison-016`、`turnip-comparison-017` 及本地 Git 历史。没有下载、安装、加载或切换生产版本的入口。

公开套件在临时目录准备这三份源码。离线运行公开套件时可用 `Y700_COMPARISON_SOURCE` 指定包含这 301 个提交和起点的本地 0.17.0 检出。它只作测试输入，构建 pin 保持不变。

已有三个独立检出时，从仓库根目录运行。第一条检查 12 个错配和漂移样本，第二条按顺序构建下面六个模型。可给第二条加 `--stage dual16 --stage quad17` 只重跑选定阶段，或用 `--v15`、`--v16`、`--v17` 指定同提交的完整本地源码树。每次运行的临时目录均以 `rings-` 开头，`--tmp` 指向已有的临时父目录。

```sh
python3 -B y700_turnipmetal/scheduler/test_inputs.py
python3 -B y700_turnipmetal/scheduler/run.py
```

| 阶段 | 在固定 v0.15 上选择的差异 | 提交和退休的实际用户态源码 |
| --- | --- | --- |
| base15 | 单环基准，只适配 macOS 测试替身 | v0.15 |
| fix15 | 单环快照 12d6a76 与预算 6b597dd，含整数边界保护 | v0.15 |
| dual16 | G18 双环、逐环承诺、依赖提级、校时后让出 | v0.15 |
| quad17 | dual16 加三条应用环的公平轮转、探测、退出及 fix15 | v0.15 |
| flags16 | 独立的 G18 命令缓冲区边界合同，整连接故障 | v0.16 |
| isolate17 | flags16 加四环、退出、fix15 及 2ae812f 和 4cd6dac 的队列故障合同 | v0.17 |

前四组的 `gpu_abi.h` 与 v0.15 逐字节相同。非零 `GpuIb.zero` 被拒绝，不能在批内推测命令缓冲区边界。后两组只带对应的 IB 和故障合同，不带窗口接口。每组单独编译生产者、内核核心和退休读者。上游方法编号没有区分这些合同的能力，不能把这些测试接口用于旧进程或系统包。所有模型使用 v0.15 的公共帧等待入口。即使整个连接被跳过，已登记写者仍须等待同一表面的前一个写者，这是从 4cd6dac 单独取出的顺序约束。

`sources.py` 列出输入集合、完整 SHA 和差异筛选。只接受唯一旧上下文。按相对路径排序，逐项连接 UTF-8 路径、零字节、源内容的 32 字节 SHA-256，再取整体 SHA-256。原始 v0.15、各阶段生成的编译输入都核对固定值。日志另列本地配方和测试代码的摘要。禁止把不同阶段的头、测试夹具或对象拼在一起。

`RED` 要求旧版本恰好以 1 退出且出现指定断言，编译错误、超时、异常退出或消毒器报错均失败。`LIMIT` 表示模型实际观察到的局限。共享页只保存最新的故障值，较早的独立退休区间可能收不到错误。两条环都有退出后的长作业时，单独占用才恢复的条件不成立。三个应用环驻留长作业时，第四个连接要等空环。保留原 500 ms 静止、10 s 持续忙看门狗与五连接首项位置小于 20 的测试。

## 来源和验证边界

Origin 为 yzddmr6/onepluspad-2pro-macos，Copyright (c) 2026 yzddmr6 and contributors。保留原源码文件及提取段的 SPDX。GPU core、adreno830、ArmSmmu4K、AdrenoPM4 及相应测试按各文件 MIT 等标识，板级帧等待、GPU ABI、用户态和 CX 测试按 BSD-2-Clause-Patent。具体归属见供体 `NOTICE`、`drivers/soc/gpu/Sm8750Gpu/UPSTREAM` 与各子目录许可证。此目录只分发本地配方和测试。

真实的 GpuDevice、GpuScheduler、GpuSpace、A830Rings、CP、IRQ、功耗及恢复逻辑运行在上游主机替身上。只编译了编排器和 Metal 用户态的相关函数，传输、任务、MMIO、固件执行和回调接收者均为模拟。没有构建内核、完整驱动、Metal 包或板级镜像。供体 `NativeAdrenoRing.cpp:282–289` 的保护模式控制包对后续用户 IB 的实际作用域、切换时序、功耗与物理内存适配尚未证实。禁止作为 Y700 硬件放行依据。
