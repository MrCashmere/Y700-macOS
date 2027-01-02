# TM130 FC 系统模块：遥测新鲜度与同步读取

上游依据为 yzddmr6/onepluspad-2pro-macos S130
`58fbb28c3de8e10b79753f79461ecf30169f9f17`，参考普通遥测提交
[温度读值撤销 f6918b2d](https://github.com/yzddmr6/onepluspad-2pro-macos/commit/f6918b2d13c7fb47eefc0f40ac6cd8e31957018d)
与 [SCMI目标/当前频率采样一致 f8e85819](https://github.com/yzddmr6/onepluspad-2pro-macos/commit/f8e858198391cd28961ba113863765fcac25b9a7)。
这是在本项目已适配 FC 的热控生成器上独立实现的普通遥测代码；
保留 BSD-2-Clause-Patent 的驱动标识及原热控来源。不是移植他机温控数据。

## 实际入口与验证

```
python3 -B y700_turnipmetal/v130/systems/run.py \
  --system /path/to/oneplus-1.3.0 \
  --legacy /path/to/turnip-upstream-015 \
  --elden /path/to/elden-legacy \
  --out /path/to/new-output
```

三个输入必须是无工作树修改的精确提交：
S130 如上，旧板级原源码 c5dee36fa8637bc6b558168fc0609f5ae8750547，
FC 板级适配/头文件 7852d821cf7c3cbd8ce0e70f8d89fdf22c5aaf76（已有哈希锁定）。
`stage_fc()` 经真实 `thermal.stage()` 生成 FC 旧生产热控目录，
完成板级头文件、damped 温控与本项目调度器适配后，
再对生成后的 Sm8750Thermal.cpp 做严格单次锚点替换。
不更改老镜像生成流程，不生成新的 KC 或安装包。

- 每次 poll 的域温度从有效的当期 TSENS 样本重新聚合。
  缺失删除 CPU0、CPU1、GPU 相应 Registry 温度属性；CPU 总峰值必须同时有两个 CPU 域样本。
  原先全局持久数组会把上一轮热值继续呈现为当前值。
- 原 TSENS 第一个 VALID 优先、至多三读、相邻相等的回退和12位有符号解码规则不变。
- 快速 SCMI 通道取得同域 guard 后在同一 guard 内读取当前频率及软件请求目标。
  SCMI 慢路径可能阻塞，不持 IRQ 禁止锁，不宣称跨软硬件读数原子。
  缺 guard 或无法读的快速通道不执行读取，按失败处理。
- FC 已有 85°C CPU/GPU 被动、110°C hot、125°C critical、XO 52/56/75°C
  温控阈值与迟滞、原冷却/保守的紧急降频、GPU park、halt 请求顺序都不变。
  原 critical 报告仍以临界阈值标志 critical 状态，不代表缺失传感器的测量结果。
  没有修改温度保护，也没有处理真实温度/功耗/frequency 多板差异。
- 使用实际 staged FcTelemetry.h 与 SCMI fastLevelGet；后者的通道读以合成 RAM 样本代替物理寄存器。
  R3011–3260 是250互区别 TSENS 输入/重试场景，R3261–3388 是128连续两 poll 的域可用图谱及正负读数，
  R3389–3510 是122种实际 fast/slow helper 的有效、失效、并发交错与拒绝场景。
  每行同时给出独立 oracle 和实际输出，拒绝/缺失预期正确属于 PASS 而不是硬件成功。
- 新旧生产服务的实际 poll/publish 源码还从两版实文件提取为可编译的
  主机 fixture；重用旧 FC `test_thermal.cpp` 的冷却、临界请求、传感器等断言，另外验证
  新旧服务域消失后属性的实际不同结果；这部分不计入500轮。
- C++ ASan/UBSan；默认请求 LSan，尊重调用者传入的 ASAN_OPTIONS/UBSAN_OPTIONS。云端 ptrace 限制时显式关闭 LSan，不宣称泄漏检查通过；readback 记录实际配置。
  本代码域内的读值与状态机测试为 Linux host，未进行 Apple IOKit 驱动目标链接、装机、物理读取或真实温控。

## 仍未合入的 S130 相关改动

| 上游 | 我们的已有代码 | 本轮边界 |
|---|---|---|
| `22404436` VSync IRQ 侧核/簇级 latency hold | `y700-macos/drivers/common/include/Sm8750PowerContract.h` 已有全局 hold/release；XNU k27 0061 补丁中 `sm8750_idle_pick` 与8槽 hold；`y700_idle/test.sh` 检查 FC 统计/补丁回退（不是新 IRQ hold 的硬件测试） | S130 新 `sm8750_cpuidle_latency_hold_on` 同 DpuFlip::enableIrqs 两输出一同参与。必须配对核导出与 kext、核 IRQ 路由，验证双屏转换、取消睡眠/slot 耗尽，另做配对 KC。不能假设他机 CPU0 IRQ 路由或延迟参数已适用 FC，暂不移植。 |
| `3661f276` 触摸不再强制734MHz | 本地 A830Dcvs.cpp 已有 noteInput、requestBoost、deadlineBoost 与 dark-display 抑制、唤醒提交路径；A830PowerState 管理睡眠唤起。 | 删除整个触摸 floor 可能影响原 FC8 GPU floor、首帧与外屏功耗/时序；先验证 FC 对应时序及真实首帧/静止触摸数据，不宣称省电或性能提升。暂不改。 |
| `5138a8ef` / `1060d5fb` PMF 新密钥与重复事件 | 本地 WifiSta.h/WifiNet.h 有 PMF 状态、netKeysNext/Done/Ready、原有事务与重放保护；Sm8750Wifi.cpp 的完成及队列路径已有历史 host 测试。 | 仅记录为安全互操作上游变化，本轮不移植认证、密钥、重放状态或保护规则。普通事件排队变更与密钥事务耦合，需单独安全复核并用正常授权互操作环境验证；不触及任何绕过。 |
| 传感器私有 DMA/SMMU、充电与固件策略 | FC 真实板级源、既有 ADC/XO/连接器参数、独立传感器/触控适配、睡眠取消与 UFS 保护 | 不移入他机地址、充电配置/校准或取消机制；需要 FC 实测底线及明确设备/固件版本。 |

检查 `receipt.json`、`rounds.jsonl` 和 `service-{before,after}/test.log`。
所有结论限已运行的主机代码、公开源码和对应输入，不等价于已发布或已启动系统。
