<!-- SPDX-License-Identifier: LicenseRef-MITNC-1.0 -->
# TB322FC 1.0 候选：夜览白点与双半屏颜色

**结论：应移植线性光到编码像素域的转换，不应替换 Y700 的面板拓扑。** 本次修的是候选的 Night Shift 白点，不是增加 HDR、广色域、True Tone 传感器或刷新档。原默认 TM03 生成路径维持原输出；不涉及镜像和设备。

## 真实差异

- [FC 前一候选](https://github.com/MrCashmere/Y700-macOS/tree/a547543aa126faad348ea7118e0a1a49b342d937)已通过 `patch_display.compose_color` 直接接收第一次 location-9 回调，而不是把第一帧误当作白点基准。这不等于做过颜色空间转换。它在 `NightShift::corrected` 直接计算 `base × matrix`：当系统给蓝通道线性增益 0.5 时，实际写入模型 PCC 的 18 位有符号 Q15 字为 `0x4000`（0.5000）。
- [正式上游 DpuPcc.h](https://github.com/yzddmr6/onepluspad-2pro-macos/blob/4c19514fc7847b5dd0d81e6828c0347e28923fb3/drivers/soc/display/Sm8750Dpu/DpuPcc.h) 把线性白点矩阵转换成对编码像素的近似矩阵；[上游 DpuNightShift.h](https://github.com/yzddmr6/onepluspad-2pro-macos/blob/4c19514fc7847b5dd0d81e6828c0347e28923fb3/drivers/soc/display/Sm8750Dpu/DpuNightShift.h)先转换、再与每路原有已编码 PCC 校准相乘。FC 用固定 Git 对象内的原函数，保留 BSD-2-Clause-Patent、来源和许可，核对本地 257 项表及插值函数逐字节相同，不移植另一块面板的连线。
- [生成器](panel_color.py)将新的 `DpuNightShift.h` 与旧板级路径实际生成的 `DpuSlices.cpp` 放到 `display/color/`；用户入口的 `--display-out` 从这一目录复制回放，而不是重新生成一个不相干的工作函数。修正后同一半蓝请求在第一路无工厂增益下得到 `0x5d68`（23912/32768≈0.7297，约为 0.5 的 1/2.2 次方）。第二路不同的出厂校准不会被再编码。调暗系数在校准合成之后施加。精确单位矩阵恢复两路原始寄存器字和使能状态。

## 换算的边界

对系数行和 `w`，仅在 `0<w<1` 时按 2.2 曲线的查找表比例调整；`w<=0` 与 `w>=1` 的行保持原值。定点舍入照旧。减益对角矩阵和中性灰是模型的主要目标；对一般颜色的非对角矩阵只是灰轴附近的一阶近似。最暗一小段还有表插值误差。此处不能据此推出任何物理屏幕 ΔE、实际开尔文、亮度、HDR 转移曲线或主观观感。

## 改前与改后：同一个输入、同一个判定

固定[代码提交 `bb169e3`](https://github.com/MrCashmere/Y700-macOS/commit/bb169e3d9248e8f87b4fdc1d39e6194c8127b452)（整个 Git tree `f1ebd15791870fdbb8a2c4d0d8041c26a349fa5c` 与本地测试树相同），父提交 `a547543`。测试在 Debian x86_64 使用 GCC 14.2.0，以主机内存模拟两路 DSPP。不以当前的硬编码驱动结果充当答案：[测试](panel-color.cpp)用双精度指数函数独立生成节点，以独立舍入验证 65,535 个小于 1 的正 Q16 增益；在增益 ≥1/32 的区间还与连续曲线直接比较。133 次双半屏工作样例通过生成的 `nightShiftUpdateLocked` 写入实际寄存器模型，并覆盖渐变、带负数的混色、不同工厂校准、亮度修正；另测空/异常输入、灭屏延后、亮屏重放、读回失败后恢复和精确撤销。**不是 721,379 个系统 API 或 133 台设备。**

| 同一测试项 | 原 FC 路径 | 新候选 |
|---|---:|---:|
| 实际执行的断言 | 721,379 | 721,379 |
| 与参考不符 | 458,490 | **0** |
| 直接程序退出状态 | 1 | 0 |
| 双半屏工作样例 | 133 | 133 |
| 半蓝的第一路 PCC Q15 字 | 0x4000 | **0x5d68** |

工作函数文件 SHA-256 前后同为 `ae37683f3c80c27dbc642f49a11bdae089538f8866ad2d39483d4e56f3237ba1`，改变的是它实际包含的颜色头文件，不是替换设备模型。颜色对照与显示组均启用 AddressSanitizer、UBSan；此主机未测 LeakSanitizer。完整数字见[机器可读结果](coverage/panel-color.json)。

## 像素格式、缩放、刷新：保留什么

| 项目 | 核对、选择与本次证据 |
|---|---|
| 内屏缩放 | [正式上游 DpuFlip.h](https://github.com/yzddmr6/onepluspad-2pro-macos/blob/4c19514fc7847b5dd0d81e6828c0347e28923fb3/drivers/soc/display/Sm8750Dpu/DpuFlip.h)要求 `path.count == 2*kPanelLinks`，不能照抄到 FC 双链路、两 VIG。保持 `1904×3040`、两半各 952 和双路相位连续。板级 [1524×2432 的实例](../PANEL-SCALE.md)中两路各读取 762 列有效数据、接缝各补 6 个样本。夜览不改变几何与取数预算。 |
| 渠道和布局 | 本次修改在显示颜色变换，不把 AGX/UBWC 当作线性 BGRA。保持 1524 宽的 6096 紧排与 6144 对齐行距的区别；UBWC 实例另含 77,824 B 标志区。原测试真实运行了缩放/线性/UBWC 切换、原生恢复及外屏 QHD/UHD 情形。没有宣称得到新像素格式。 |
| 刷新率 | 保留 FC 默认 60/90/120/165 Hz，未加 30/144 Hz。内屏换帧模型按默认档和 165 Hz 接缝回放；另跑既有 `test_refresh_table.py` 四组，核对四档/实验五档不能混用。这些不是面板频率实测，144 Hz 仍是独立实验。 |
| 目标阻塞 | Apple 框架的 panel-frame-personalities 在 Linux 不可执行。未编译/链接目标 DPU 驱动，未在 FC 实机加载、校色或确认夜览开关有效。 |

## 离线复现

准备本仓库完整历史（浅克隆另取 FC 基线 `7fd1e81`）、OnePlus `4c19514`、TurnipMetal `ccfdb606`、旧显示来源 `c5dee36f`、FC 板级 `7852d821` 的干净本地 checkout。输出目录必须是新的。下例的四个路径请换成实际路径：

```sh
export Y700_HOST_CXX=g++ Y700_HOST_CC=gcc
python3 -B y700_turnipmetal/v100/panel_color_replay.py \
  --system "$SYSTEM" --legacy "$LEGACY" --elden "$ELDEN" --out ./color-comparison
python3 -B y700_turnipmetal/lab.py --tm100 \
  --system "$SYSTEM" --turnipmetal "$TURNIP" --legacy "$LEGACY" --elden "$ELDEN" \
  --display-out ./display-check
Y700_ELDEN_SOURCE="$ELDEN" python3 -B y700_turnipmetal/test_refresh_table.py
```

`panel_color_replay.py` 校验路径的 Git 版本、旧版特定错误、新版特定数值、同一工作函数、相同数量的判断和 sanitizer 日志。不能用编译器缺失、不同测试或空输出充当旧版红对照。本次正式入口退出 0：panel、dp、cursor、color、bands 五组通过，Linux 的 Apple framework 测试明确 BLOCKED。第一次在 x86 重跑时还发现两项夹具问题：缓存光标测试包含了 ARM 屏障指令；分带测试写死编译器名并使用 Clang 专有类型特征。修正仅用于主机测试，分别使用主机内存栅栏、用户选择的 C++20 编译器和等价类型断言，不改变 ARM 设备屏障。普通 `--display-out` 仅要求新候选正确，不把历史失败算进新候选。
