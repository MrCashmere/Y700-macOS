# FC UFS：1.1 完成回调的专用工作线程（实验性源码）

本层处理普通异步完成发布/消费，不访问磁盘。参考 OnePlus 1.1 的 [6d61acd](https://github.com/yzddmr6/onepluspad-2pro-macos/commit/6d61acd81ae16768d64a16d3b2b22bd046ae9ea7)，保留原 [BSD-2-Clause-Patent 许可](LICENSE.ufs)。**不采用**同版本 WriteBooster 设备配置；不改实际存储读取/写入、分区、缓存策略、初始化/重置命令、目标镜像或维护工具。1.0.1 FC 已有延迟 IRQ 先收割、empty hint、限幅和存储带宽/QoS 租约，本层不重复计作 1.1 新功能。

- 真实 `UfsAsyncEngine::waitForCompletions()` 在与入队相同的 IRQ 锁内观察环并登记等待、释放锁后才阻塞，避免登记和阻塞之间的丢唤醒。实际 callback 仍在锁外运行；保留主线程的直接等待器及整个 TM100 的回调环/回调退役逻辑。
- 真实 `NativeUfs.cpp::scheduleDelivery()` 允许至多四个独立 callback worker；发布数不小于有效 worker 数时唤醒组，少量发布只逐个唤醒。FC 不升线程优先级（不能据此承诺实时性）。**本地 FC 补充**：原初始化尚未成功时沿用既有 deferred call；在 IRQ 模式成功以后才启动专用线程，避免重试初始化时碰到未加锁的旧 reset。启动失败零线程沿用原 deferred-call 路线；部分线程成功仍能消化全环。目标线程不运行过，本地只证明这些分支调用/队列契约，未证明内核导出、真实调度、公平性或卸载生命周期。
- 不改 FC 的固定板级/总线配置、StorageVote.h、Sm8750Bandwidth.h、RootTransportLayout.h、UfsCpuQos.h。源差异精确门控，三个改动文件及四个未改契约文件的内容必须匹配锁定 SHA-256。

## 复现（CPU-only）

```sh
python3 -B y700_turnipmetal/v110/storage/run.py --system /path/to/locked-system-1.0.1 --out /tmp/tm110-ufs-host
```

`system` 必须固定在本项目 TM100 用的公开 `c19de4b5e850b762a1ce3d471b4d2b8133ddfad8` 干净检出。输入 FC 历史对象及上一轮的只生成源入口不变。输出新目录包括已适配源，完整通过才落下 `fc-storage-result.json`。**没有可刷包**。使用 GCC 14.2 ASan+UBSan；本云环境 ptrace 不兼容 LeakSanitizer，需另设 `ASAN_OPTIONS=detect_leaks=0`；无法声称泄漏验证。

| 已运行的主机证据 | 结论 |
|---|---|
| 真实 NativeUfs 提取的调度分支 & 主机内核调用桩 | 旧 50 场景250断言0失配（原本并未错误）；新 50场景231断言0失配，覆盖零、部分、完整四线程及 count 0…9 |
| 真实 `UfsAsyncQueue.h` 的登记/阻塞 | 256 次入队在登记前 + 256 次入队在登记后阻塞前，共512，均恰好回调一次 |
| 同一真实队列、4 个实际主机线程 | 5000 轮15000个虚拟完成，无遗失/重复 |
| FC 1.0.1 全部 async_queue 及增量同套 | 原版和新候选都过，包含已有直接等待、错误/超时、并发回调等内存模型 |
| FC 原 empty-hint delivery 和存储资源租约套件 | 全过；不改旧锁内消费、延迟补收、嵌套回调、恢复顺序、租约资格 |

上述内存模型与实际源提取并非 XNU 目标链接或完整驱动加载；不等于真实 UFS 峰值、时延、功耗、休眠/硬唤醒。以六 SKU 真机结果作为完成条件仍缺。没有启动系统、执行维护命令或操作任何块设备。
