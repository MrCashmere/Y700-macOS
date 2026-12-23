<!-- SPDX-License-Identifier: BSD-2-Clause-Patent -->
# Y700 Gen 4 双 AW86937

由 [ErhaiTouch 的工作线程](../y700_peripherals/feedback.cpp) 调用 `extern "C" int y700_pulse(unsigned mask)`。1 为左，2 为右，3 为双侧。请求成功返回 1，失败或忙返回 0。此调用会休眠，只能从线程上下文发起。SE6 GPIO56/57 必须空闲，不可同时启用其他板的 ErhaiKeyboard。两颗器件的七位地址为 0x5a 和 0x5b，低有效复位 GPIO127 和 119。IRQ 99/95 未接管，故障以寄存器轮询检测。

板级依据见 [Elden 设备树](https://github.com/h0cheung/tb322fc-linux-kernel/blob/bf96c3d4048973298ede78487177c6f1b4f6bc0f/arch/arm64/boot/dts/qcom/sm8750-lenovo-elden.dts#L1417-L1446)。[AW8693x 停机寄存器定义](https://github.com/h0cheung/tb322fc-linux-kernel/blob/bf96c3d4048973298ede78487177c6f1b4f6bc0f/drivers/input/misc/aw86927.c#L323-L344) 指定先选择 STOP 模式再触发 GO。若待机未确认，拉低已识别器件的复位脚。初始化仅使用公开的 RAM 单次播放路径，保持限幅、过流、温度和电压保护。

运行 `bash test.sh`，默认使用 [inputs.py](../y700_peripherals/inputs.py) 提取的 ../../peripheral-build/private/wave.inc，可传入自定义目录。私有波形不纳入源码。测试核验固件 SHA-256、arm64e 导出符号、阻止错 ID 写入、SRAM 冷加载全回读、热路径损坏、双侧先准备后相邻写入 GO、待机超时、运行故障及每笔传输失败。异步请求入队与物理播放成功应区分，以 `machdep.y700_haptic_result` 和日志检查驱动结果。

当前只用经校验的 1436 字节版本，第 4 个波形，增益 0x20，无循环。GO 后分四次各睡眠 2 ms 并轮询，实际时长还包括总线和调度开销。冷启动需完整加载回读，热路径核验目录、当前波形和尾部。两侧以相邻 I²C 写入启动，仍存在总线时差。未验证本机机械强度、频率、校准、唤醒恢复或游戏手柄反馈。
