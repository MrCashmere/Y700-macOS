# FC / G130 GPU 兼容性验证

正式配对：S130 `58fbb28c3de8e10b79753f79461ecf30169f9f17` 与 G130 `59a4371f7d77ec0a1c6a22aea0a7f6aa04f89cd7`。此目录只针对源候选的普通 GPU 功能。

- `overlay.apply(graphics)`：核对 G130 Capability 源文件完整 SHA-256，将 WindowServer Apple1–3 与 XR10 禁用、普通应用 Apple1–7 与 XR10 支持、旧 FeatureSet 经同一 Family 决策的逻辑接入 FC 自有的可测试策略头。Mac/Common/MacCatalyst/Metal 族仍以 G130 声明为准。
- ABI3 必须整组 kernel/backend/driver/shared ABI 一起构建；ABI2 历史产物不能混用。G130 `GpuEventCreate` 包含 IOSurface 端口，使用原有可见性检查；同一 IOSurfaceSharedEvent 的不同句柄在 kernel 共享时间线，CPU/GPU 信号只能推进值。普通共享事件/队列生命周期测试不代表目标站点上的授权或安全能力。
- `bac57233`：BlockWritesOnly 进入 writtenByShaders，保留 G130 纹理 mip 与 view 的写入路径；`bf6670d5` 只在覆盖来源内容的符合条件的 pass 省略转换；`5a12daf3` 修订已关闭 queue 的 prune；`ca5ca2f7` 清理 sampler LOD NaN 与 ±0（FC 历史 R150 已验证 ±0）并排除自身拷贝。上述生产源码随固定 G130 整组移植，不另写替身。它们的原生纹理渲染、后台 Vulkan 执行、macOS IOKit/IOSurface 实现仍需要相应实际平台和运行时。
- R1511–R1610：50 个 family 实际查询、50 个 legacy feature set 实际查询，覆盖 WindowServer 和普通进程两种角色，共同检查 XR10。通过编译最终接入 driver 的同一策略头，并提取实际 staged G130 family 声明（纯数值独立 oracle）。
- R1611–R2010：4 类、每类100个参数化条件组合，直接链接实际 G130 kernel core + upstream Rig。跨进程事件、双队列多事件、取消连接回调、通知申请失败后队列恢复；覆盖 0/1/UINT32_MAX/2^63/UINT64_MAX-64，差值1/2/4/7/16，与四种不同到达/退役序列。拒绝未经 host 模型允许的事件查询以及共享事件 kernel wait；没有旁路检查。
- 复验入口：`python3 -B y700_turnipmetal/v130/gpu/run.py --graphics /path/to/staged/G130 --out /new/empty/path`。先执行 upstream stock gpu-device、sparse-memory，随后执行 500 场景。编译启用 ASan/UBSan，默认尝试 LSan，尊重调用方 ASAN_OPTIONS。上游 stock kernel host 脚本明确关闭 LSan；本云端直接启用它报 ptrace fatal，不能宣称通过。若按上游 host 模型范围复验，仅对本 GPU runner 设 `TM130_GPU_MODEL_NO_LSAN=1 python3 -B ...`，不会影响其他模块；receipt.json 包含工具链、源码 hash、执行命令；rounds.jsonl 每轮记录参数及结果。

WindowServer 1536MiB 为 FC 板级预算路径（v120 的 `gpu_target/FcGpuBudget.h`），本目录不改它。G120 本来已使用 Apple1–3 全局配置，因此 G130 保留该 compositor 路径不能被称作同机 blur 提速。G130 上游实际硬件测试与本项目 FC 实机帧率/MetalFX/10-bit/DP/UBWC/链接签名结果不能互相代替。


## 已定位的上游 host 测试不稳定

原 G130 `tests/kernel/gpu-device.cpp:besideALargeSurface` 要求两个真实 host 线程恰好在 200MiB 映射/解映射首片、末片之间经过调度。原测试自己注释承认 busy host 会错过窗口，最多重试20次。首次 stock 测试通过，但另一次直接复跑出现 `unmapped && mapped` 断言（伴随云端 LSan ptrace fatal）。不能把该现象称为实际 GPU 驱动故障。

`fixture.py` 基于三个文件的完整 preimage SHA-256。仅在 `GPU_HOST_TEST` 编译条件下，GpuSpace 真实 map/unmap 每片成功后、实际锁守卫释放后调用 host witness；明确用两个信号量 rendezvous 验证另一线程能在首片改变、末片尚未改变时提交。保留首片、末片、实际提交及最终状态断言；10 秒超时为失败，不是自动重试，不更改目标 KEXT 代码路径。每轮测试前后检查 Rig 的失败计数，结束显式回收 HostSched。
