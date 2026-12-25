<!-- SPDX-License-Identifier: BSD-2-Clause-Patent -->
# TB322FC 双口充电遥测

[`lab.py --ports`](../y700_turnipmetal/PORTS.md) 只在临时电源驱动中加入[直充估算](Y700DirectPower.h)。默认构建沿用原有上报方式。PBM 的 WLS 字段在本机对应短边 USB-C。

电池正在充电、样本有效、输入电压至少 7500 mV、电池净充入功率超过 10000 mW，并且测得的输入功率大于零且小于电池净充入功率的一半时，`PowerTelemetryData` 新增 `Y700EstimatedInputMw`。它将电池净充入功率与降压支路读数相加，单位为毫瓦。该估算未计入转换损耗。保留所选端口的原始 `SystemPowerIn`、IBUS、适配器额定值和 PD 合约，不累加两口读数。双口同时在线时排除已知 OTG 输出，满足上述直充条件时优先选择高压支路。条件失效就移除估算字段。

选口和估算共用充电条件。电池在场标志须为 1。电量按原映射器的规则四舍五入，读数从 99.50% 起按满电处理。满电、暂停充电或电池不在场时，忽略滞留的充电状态，按端口测量值选口，不发布直充估算。电池不在场时同时清除正在充电标志。

UCSI 通知尚未解析时，在原有 15 秒有效期内继续排除最近确认为 OTG 输出的端口。这个判断只用于排除输入，不延长状态有效期，也不恢复旧 PD 合约。测试同时覆盖两个端口、时间戳回退和到期边界。

在仓库根目录分别运行默认版和实验版。

```sh
bash y700_dual/test_power_telemetry.sh
bash y700_dual/test_power_telemetry.sh --estimates
```

[测试](test_power_telemetry.cpp)复现上游实验 89 的三组样本，估算分别为 49594、50812 和 45677 mW。另测无效读数、端口角色、拔线、满充、反向电流和弱电源下的低电量保护。试链接会验证重编的电源对象没有引用 PBM 写接口。

[十组限充与旁路模拟](tests/elden_charge_limit.cpp)仅在主机运行。另加四种故障场景，在请求被拒后分别模拟遥测丢失、电量越界、零电量和拔线，再检查恢复超时、断链、迟到回复和重连。模拟生成的控制和恢复请求均须被本地 `pagani_bm_set` 拒绝。模型头禁止编入内核。真实固件的热保护、低电量优先级、断链、关机和异常恢复仍须独立验证。当前固件继续管理充电，未开放任何限充或旁路写入。

算法和模拟来自 [Legion 补丁 05](https://github.com/chenyuhao0628/legion-y700-gen4-macos/blob/0c58a093b16317806a316ee00e1ce1d38c12a14b/patches/v0.15.0-elden/05-power-charge-thermal.patch)。参见[来源说明](../NOTICE)与[许可](../LICENSES/legion-y700-gen4-macos.txt)。
