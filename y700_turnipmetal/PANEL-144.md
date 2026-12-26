<!-- SPDX-License-Identifier: BSD-2-Clause-Patent -->
# TB322FC 内屏 144 Hz 独立候选

仅在 TurnipMetal 03 上显式指定 `--panel-144` 才会生成五档模式表。四档对照和候选都以 120 Hz 启动。五档候选使用 elden 板表顺序，Timing ID 为 1000 加板表索引，排序分数由 1005 递减到 1001。属性重建时仍先列当前档位，ID 和分数不随列表顺序改变。内屏仍由现有 Hz 接口切换。

| Timing ID | 四档对照 | 旧五档候选 | 当前五档候选 |
| --- | --- | --- | --- |
| 1000 | 120 Hz | 120 Hz | 120 Hz |
| 1001 | 60 Hz | 60 Hz | 165 Hz |
| 1002 | 90 Hz | 90 Hz | 144 Hz |
| 1003 | 165 Hz | 165 Hz | 90 Hz |
| 1004 | 无 | 144 Hz | 60 Hz |

**候选之间的偏好不兼容。** 旧的 1001 请求在新表上会选中 165 Hz，反向切回会选中 60 Hz。构建开关无法隔离 WindowServer 已保存的状态。仅在独立、全新的显示偏好环境中验证，两方向均不要沿用另一份表的配置或直接原地升级。此实现不读写系统偏好。旧五档产物用构建时的版本复验，当前回读会拒绝旧表及混表。四档对照的 ID 与回读规则仍独立。

## 时序和来源

[Legion Y700 Gen4 macOS 的板级配置](https://github.com/chenyuhao0628/legion-y700-gen4-macos/blob/7852d821cf7c3cbd8ce0e70f8d89fdf22c5aaf76/boards/elden/board.toml#L120-L145) 已列出 CSOT PP8807HB1-1 的五档参数。版权归 chenyuhao0628 及贡献者，见 [BSD-2-Clause-Patent 许可](../LICENSES/legion-y700-gen4-macos.txt)。生成头的水平前后沿与同步宽度覆盖两条链路，转换为硬件档位时按单路取值。PowerKit 的测试对照已校验摘要的板级文件生成头，按频率逐档核对前后沿和同步宽度。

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
- 如需本机离线构建，按[独立构建和回读流程](README.md#本地构建和回读启动候选文件)在 `--boot` 与 `--verify` 两条命令中同时加 `--panel-144`，使用新目录。四档对照使用不带该开关的单独构建和独立显示状态。不要叠加触控实验。

## 目标机待验收

在同一设备、相同负载和亮度下分别记录五档的系统设置选项、实际两路扫描率与报告值、欠载和掉帧、触控及功耗。每档覆盖短睡与长睡、接坞与离坞、外屏切档及带宽竞争。分别核对唤醒后的选中档位和实测频率。仅凭设置页或模拟结果不能判定 144 Hz 可用。额外寄存器读回的耗时仍待测，若唤醒持续失联可能需要重新启动。
