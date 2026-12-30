# FC 1.1 刷新率事务：拒绝模式后的受限回退

此普通显示源码候选参考 [OnePlus fce57b5](https://github.com/yzddmr6/onepluspad-2pro-macos/commit/fce57b5ddb011012a2b1cff62f71dfa3295db01e) 的拒绝模式清理原则。保留已有 FC `y700_turnipmetal/refresh.py::prepare` 和 `y700_refresh/dpu_refresh.cpp` 双 DSI 生成路线及 [BSD-2-Clause-Patent](LICENSE.display)。未覆盖 OnePlus DpuTiming 表；不启用 30 Hz 或改动 FC 已公布的 60/90/120/165 Hz，独立 opt-in 144 Hz 不在本验证内。

原版本已经拒绝无效 IOMFB mode setter、保留 timing ID 和保守带宽 floor，但一次可恢复的 DSI 时序读回不匹配可能留下目标字和 `timingUnconfirmed`，下一次显式操作才能重新准备。新候选：

- 仅此前已有明确确认并发布的刷新率、没有前次未确认事务，第一次切换的 CTL 已 latch 且两路 frame 都推进，时序读回结果可读但不匹配，才有回退资格。
- 在原 transaction lock 内再次检查双 INTF/DSI 活跃、COUNT_EN、全部相关时序读回和 CTL 全部 flush 位、两路安全 scanout 窗口。任何条件失败都不再发第二次时序提交，维持旧版不确定性和保守带宽。
- 资格通过最多尝试一次上次已确认时序；保留 max(old,target) panel floor、独立 DP vote。回退成功仅重新确认旧 mode 和旧 floor，原请求仍返回拒绝。恢复失败不提前确认或继续循环，后续依赖既有显式重试。

[65ccd09](https://github.com/yzddmr6/onepluspad-2pro-macos/commit/65ccd093113c1e0a474a735bb6f8f29d8a122086) 静止 30 Hz 的输入预测未移植：FC 稀疏 I3 VBL 与物理 mode table 不同，需验证真实输入到面板画面延迟。[365fcd7](https://github.com/yzddmr6/onepluspad-2pro-macos/commit/365fcd74a976733e3254ee7bb736dc29089187b7) 睡眠中排队先返回成功未移植：FC 的 GOP 成功后发布 IOMFB 属性与计时，不能在真实 mode 尚未应用时提前确认。保留原休眠契约。

## 复现（CPU-only、无设备）

```sh
python3 -B y700_turnipmetal/v110/refresh/run.py --out /tmp/fc110-refresh
```

新建外部目录保存实际生成的 `source/y700_refresh/dpu_refresh.cpp` 和未改 GOP 源，全部核验后落下 `fc-refresh-result.json`。只调用现有生成器 source/host 分支，不调用其目标 install/build。固定 DPU 新旧、GOP、模式表与宿主 fixture 摘要。Linux 可用本机 C++ 替代固定 clang 路径，原 ASan/UBSan 不变，本轮 GCC 14.2；ptrace 限制下另设 `ASAN_OPTIONS=detect_leaks=0`，泄漏未验。

- 同一真实生成源的模拟器，12 个有向切换 × 7故障 × 两种 DP vote = **168 场景、1848 检查**，旧 144 个失配 → 新 0。包含短暂故障、时钟失效、另一 flush 未清、窗口变 blank、读回全 1、前次不确定、第二次恢复仍拒绝。断言提交次数、DB 结束、GOP timing ID 保持、原 mode 完整时序、panel/DP vote 与正常后续显式重试。
- 原有完整 FC 主机模式事务套件原/新均通过：16 对模式、12有向切换、96 失败场景、120 无效 INTF 读，192 注入 = 0误确认/0不安全写/0提前返回；原有冷唤醒校准、30 Hz 拒绝、QHD240/UHD60 vote 仿真不变。

真机时钟、实际 DSI latch、无闪烁、睡眠切换、触控响应与功耗未验。本候选没有进入安装对象、没有操作设备。
