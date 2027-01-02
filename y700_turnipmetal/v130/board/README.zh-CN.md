# S130/G130 FC GPU 预算补充验收

不计入 R1511–R3510。输入为干净且内容验证的 S130 `58fbb28c3de8e10b79753f79461ecf30169f9f17` 与 G130 `59a4371f7d77ec0a1c6a22aea0a7f6aa04f89cd7`，必须符合上游 lock。生成的 FC board source 使用主线既有 `FcGpuBudget.h`（WindowServer 默认并严格要求 1536 MiB），同时经过 G130 实际 `GpuDevice::info` 和 `keptLocked` 函数检查；普通客户端可见预算保留 `wired - 2*1536 MiB`，无效请求拒绝。未假定 FC board input 或 GPU firmware 的可用性。

1. 直接复用原 160 个预算场景。检查保留 1536 MiB、物理内存/上限、申请/释放，以及应用和 WindowServer 两种标记的实际预算一致性。
2. 复跑原 49 个 presentation classifier 场景，和 G130 源码 ABI3 一起编译，但这不是物理 scanout 证据。
3. 实际 S130 `NativeAdrenoRing` + C PM4 辅助代码以 in-process array 驱动跑 18 轨迹和 6038 synthetic submissions，包含 wrap/backpressure/recover；没有 register I/O 或设备连接。
4. 可选精确 Clang 21.1.8 以 freestanding 编译五个未链接 Mach-O ARM64e 对象：ABI3 leaf、PM4、G130 ArmSmmu4K 三个 C 单元。只检查 ABI/架构和可编译性，不是完整 GPU 驱动或 macOS target。SDK/KDK、FC 专用 GPU 输入及固件仍缺失，绝不生成可安装目标。

```sh
ASAN_OPTIONS=detect_leaks=0 python3 -B y700_turnipmetal/v130/board/run.py --system /path/S130 --graphics /path/G130 --out /tmp/fc130-board
# 若已准备允许使用的固定 LLVM21.1.8：
ASAN_OPTIONS=detect_leaks=0 python3 -B y700_turnipmetal/v130/board/run.py --system /path/S130 --graphics /path/G130 --out /tmp/fc130-board-cross --clang /path/clang
```

此 cloud 环境仅显式关闭 LSan、使用 ASan/UBSan；脚本不覆盖 CI 的 leak 设置。CI 必须启用 detect_leaks=1。若不传 clang，不宣称 ARM64e 对象已构建。所有输入树绑定、board 模板 SHA、检查日志与未链接对象摘要写入输出目录收据。没有任何设备连接、固件构建或刷写行为。
