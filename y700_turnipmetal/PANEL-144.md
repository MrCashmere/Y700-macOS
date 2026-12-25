<!-- SPDX-License-Identifier: BSD-2-Clause-Patent -->
# TB322FC 内屏 144 Hz 独立候选

仅在 TurnipMetal 03 上显式指定 `--panel-144` 才会生成五档模式表。四档对照和候选都以 120 Hz 启动。原来的模式 ID 1000–1003 不变，144 Hz 使用 1004，排序分数 997。切换成功后重新生成属性时，当前模式排在首位。该逻辑不保存跨重启偏好。

## 时序和来源

[Legion Y700 Gen4 macOS 的板级配置](https://github.com/chenyuhao0628/legion-y700-gen4-macos/blob/0c58a093b16317806a316ee00e1ce1d38c12a14b/boards/elden/board.toml#L120-L145) 已列出 CSOT PP8807HB1-1 的五档参数。版权归 chenyuhao0628 及贡献者，见 [BSD-2-Clause-Patent 许可](../LICENSES/legion-y700-gen4-macos.txt)。仅使用该源的时序数据。PowerKit 的测试对照已校验摘要的板级文件生成头，按频率逐档核对前后沿和同步宽度。

[本地时序表](../y700_refresh/refresh_table.h)在 144 Hz 下每路水平前沿、同步、后沿为 50、16、16，压缩有效区为 254。垂直前沿、同步、后沿为 481、4、50，有效区为 3040。每路 336 × 3575 × 144 与 165 Hz 的 336 × 3120 × 165 同为 172,972,800 个时钟周期每秒。IOAV 继续用未压缩的逻辑光栅表示 1904 × 3040 面板，固定同步率为 144。实际切换由原来的双路事务驱动，DRAM 预算按全宽计算，144 Hz 与 165 Hz 需要相同带宽。

[回读](lab.py)分别检查 NativeGopDisplay 和 Sm8750Dpu 中的模式表。PowerKit 冷恢复保留睡前快照，并对候选增加两路 INTF 时序检查。捕获阶段拒绝全 1 的时序字。唤醒或撤销休眠时，计数器开始前进后先比对两路各六个稳定字段，再恢复中断。条件未满足则继续暂停翻帧。

## 离线复验

按[上游准备步骤](README.md#仅用公开源码复验)设置 Python 3.11+ 和 v0.15.0 源码。PowerKit 模型还使用[指定的板级源](../y700_powerkit/README.md#源码构建)。在仓库根目录运行下列命令。

```sh
python3 -B y700_turnipmetal/lab.py --tm03 --host-only
python3 -B y700_turnipmetal/lab.py --tm03 --panel-144 --host-only
PYTHONPATH=y700_turnipmetal:. Y700_TM03=1 Y700_TM03_PANEL_144=1 python3 -B - <<'PY'
from pathlib import Path
from tempfile import TemporaryDirectory
import refresh
from y700_powerkit import cold
with TemporaryDirectory() as folder:
    out = Path(folder).resolve()
    refresh.prepare(out, powerkit=True)
    cold.test(out / 'cold')
PY
```

- [切换模型](test_modes.cpp)覆盖每个版本的 25 组组合、20 组有向跨档、160 次失败恢复和 320 次故障注入。比较未接 DP、QHD 240 Hz 和 UHD 60 Hz 时的共享带宽申请，检查带宽等待期间的窗口变化、单侧读回异常和右路延迟。
- [冷恢复模型](../y700_powerkit/test_repeated.inc)对两种 AHB 时钟来源和每一档各连续恢复两次，逐项比较两路 INTF 和 DSI。另行模拟单侧时序写入丢失，旧恢复逻辑在 8 个场景中都误放行，候选在这 8 个场景中都保持暂停。短时唤醒模型每档扫描 1000 个起始相位。
- 如需本机离线构建，按[独立构建和回读流程](README.md#本地构建和回读启动候选文件)在 `--boot` 与 `--verify` 两条命令中同时加 `--panel-144`，使用新目录。回退时去掉该开关并使用原四档对应的构建。不要叠加触控实验。

## 目标机待验收

在同一设备、相同负载和亮度下分别记录五档的系统设置选项、实际两路扫描率与报告值、欠载和掉帧、触控及功耗。每档覆盖短睡与长睡、接坞与离坞、外屏切档及带宽竞争。分别核对唤醒后的选中档位和实测频率。仅凭设置页或模拟结果不能判定 144 Hz 可用。额外寄存器读回的耗时仍待测，若唤醒持续失联可能需要重新启动。
