<!-- SPDX-License-Identifier: LicenseRef-MITNC-1.0 -->
# TM110：FC 双口 UCSI 源角色不误报输入协商错误

来源：[OnePlus 1.1.0 的 806807b](https://github.com/yzddmr6/onepluspad-2pro-macos/commit/806807bac5cf358ffb999017d699f15f761264f5)，作者 yzddmr6，BSD-2-Clause-Patent；保留本地 ChargeContract.h 的 Leo Zhang 原版权。独立校验新增候选，同一主机的旧源和新源都会生成；**既有 TM100/TM03 不变。**

## 为什么确实需要修改

FC 本板有两个 USB-C 插口。本板已将 `ErhaiPower.cpp` 的 UCSI 收包交给实际 `y700_receive`，而非仅依赖 OnePlus 单口参考。 `y700_dual/dual.c` 的 `commit_selected` 调用生成的 `Y700Contract.h::sm8750_contract_publish`；它曾以 `valid || !stage_pd` 判定错误。当平板已供电给外部 PD 设备时，本机并不是 sink，不拥有 sink 的 RDO 授权；`valid==false` 正确，但 `last_error==RDO` 错误。旧版会显示 UCSIError 6，并令下一次定时状态观察先发额外的探测。修复在**两个实际消费者**共享的生成头中统一改为 `valid || !stage_pd || !stage_sink`，其余字段、阶段、时限、ACK、路由、PBM 命令和电源策略不动。非 PD 状态、有效/无效的 PD sink 继续分别按旧规则处理。

- `ChargeContract.h` 给 FC 的 `ErhaiPower.cpp`、`PowerSourceMap.h` 等使用。
- `Y700Contract.h` 给双口收包 owner 使用；生成器沿用已审 FC 的 `route_change`、`drain_status`、`commit_selected` 回调挂接。生成 `Dual.c` 直接调用既有 `additions.dual_source` 和 `dock_sleep.dual_source(idle=True)` 的纯源级变换，**不执行**历史 overlay、目标构建、硬件或镜像工具。
- 用同一生成态的 `ErhaiPower.cpp::connector` 原函数做属性发布；`Y700Supply.h::y700Input` 验证同口输入测量与协商值的区分，源角色时拒绝把滞留的 PBM online 值或 RDO 视作输入授权。生成前后除这两个头外，其余文件逐一比较 SHA-256，必须完全一致。

## 可重现旧红新绿

预先准备干净的正式 OnePlus `7e6ee045c7da64aacc8f24fb7ec8e6a7ea2e34e0` 检出。输出目录必须不存在。此命令只创建主机临时源码、测试程序及日志：

```sh
# 仅云沙箱 ptrace 环境下使用 detect_leaks=0；其他 ASan/UBSan 不关
ASAN_OPTIONS=detect_leaks=0 python3 -B y700_turnipmetal/v110/board/power.py \
  --system /path/to/oneplus-v110 --out /tmp/fc-power110
```

在 Linux x86_64 / GCC 14.2.0 上完整跑通：

- 2 个连接器 × UCSI 1.1/2.0 × 6 种状态，共 **24 个实跑 lane**。6 种状态为 PD source、有效 sink→source、有效固定 sink、有效 PPS sink、坏 RDO sink、非 PD。旧/新使用同样的 632 次检查。旧 **24/632 失败**，新 **0/632 失败**，且预期失败数量不符即拒绝。
- 旧的八个 PD source lane（含角色切换）每个恰好三处失败：合约状态 last_error、公开属性 UCSIError、下一次 refresh 的 GLINK 请求类型。新的源角色仍可报告有效 connector status，但 contract/pdo grant 不可用；角色切换回收之前的 ContractMillivolts、ContractMilliamps、SourcePDOs；没有把新的属性标成输入充电。
- 其余十六个 lane 两侧均通过。坏 RDO 仍报错、过期快照仍失效。每个 lane 独立进程，模型实际使用带 MODEL 的生成 FC 双口 C worker 与主机 PPM wire GET/ACK；没有连接真实插口。
- 新生成源码再跑原 v100 power_candidate.exercise 全部七组 PASS：3%/2%弱电、唤醒与离线紧急、40 Hz 电量通知、PBM只读/超时、双输入与匹配PD、待通知与OTG拒绝、估算直充及实测IBUS不修改。ASan/UBSan 无报告；ptrace 环境不支持 LSan，未做泄漏验证。

result.json 包含两个版本断言数、24 个 lane 的结果、新源 SHA-256；每 lane 有日志。可从统一源码入口使用 `power.exercise(out, system)`；独立源码生成 `power.stage(out)` 不执行测试，不提供打包或目标工具。

## 对慢充的准确意义

此修复消除**平板为 source 时**错误的输入协商错误及额外探测，不是修改 sink 的充电电流、PDO 请求或快充策略，也不擅自更换板级配置。错误消失与瓦数提升没有因果保证。FC 原板的固件自主充电、双端口排他规则、UCSI 丢失时的保守降级全部保留。快充瓦数只能由经过合法授权且恢复条件充分的实机观测确认；本轮只读主机观察器结果不能声称获得更高功率、硬件唤醒、PD 角色切换实际延迟或目标驱动链接成功。六个 SKU、TB322FU 和真实外设均未验。
