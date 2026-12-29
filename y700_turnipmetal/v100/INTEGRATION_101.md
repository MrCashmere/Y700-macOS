<!-- SPDX-License-Identifier: LicenseRef-MITNC-1.0 -->
# TB322FC 1.0.1 源码移植

本次从 `main@50656e5` 起步。默认源码入口仍为 TM100，目标是国行 TB322FC 16+512。源码锁、主机测试、目标系统链接与实机验收分开记录。历史打包版本仍为 0.17.1，UniToolKit 工具为 0.17.2。

## 已接入的路径

| 模块 | 1.0.1 的行为 | 对照与验证入口 |
| --- | --- | --- |
| 图形 | 按 [inputs.toml](inputs.toml) 配对系统、驱动、编译器与 Mesa。支持堆上的纹理缓冲区和大顶点属性偏移，减少多分支着色器编译的内存开销。带独立顶点缓冲区的间接命令仍受上游限制。去掉与上游重复的两段补丁。 | [系统增量](https://github.com/yzddmr6/onepluspad-2pro-macos/compare/4c19514...c19de4b) · [图形增量](https://github.com/yzddmr6/TurnipMetal/compare/ccfdb606...20f5184) · `--metal4-out`、`--backend-out`、`--compiler-out` |
| 显存 | 最多缓存 4 个空闲 memoryless 分配，保留期 15 秒。内存压力通知触发清理，在锁外释放。把 Device.mm 对新头文件的依赖纳入[对象核验](fc_chain.py)。 | [上游 PR 26](https://github.com/yzddmr6/TurnipMetal/pull/26) · [memoryless.patch](memoryless.patch) · `memoryless-pool` |
| 蓝牙 | HCI 等待转换应答时允许工作线程休眠。暂停 UART 前为两次 FIFO 快照留空间，慢读端释放余量后才解除流控。保留已关闭会话的命令记账和发送帧保护。 | [PR 1025](https://github.com/yzddmr6/onepluspad-2pro-macos/pull/1025) · [PR 1026](https://github.com/yzddmr6/onepluspad-2pro-macos/pull/1026) · [工作线程回放](../../y700_ci/test_bt_worker.py) · `--radio-out` |
| 内屏 | 停扫确认后才归还熄屏时的交换。拒绝停扫时保留上一帧，唤醒时强制重放最后一份完整图层状态。失败后等待亮屏垂直消隐事件或电源切换，新的提交本身不解除等待。外屏仍用独立路径。 | [Elden df96c38](https://github.com/chenyuhao0628/legion-y700-gen4-macos/commit/df96c38) · [生成补丁](blank-wake.patch) · [7 个调度场景](blank-cases.inc) · `--display-out` |
| Wi-Fi 与 AirDrop | 26C91 的无线收发、AirLink、IRQ、网络头文件和 ABI 验证取自同一提交，保留 FC 的板级生成器、固件接受列表和发送优化。发包池先准备缓冲区，失败时归还。awdl0 不再发布为独立网络服务。首次成功接收前的组播漏帧不计入后续重连统计。 | [无线适配](wifi_candidate.py) · [发送池回放](airlink-pool.cpp) · `--wifi-out` |
| 电量 | 唤醒后的首个有效采样重新计算弱供电下的 30 秒放电观察期，断电低电量仍立即上报。沿用双口输入、硬件保护和固件充电策略。 | [上游 1675322](https://github.com/yzddmr6/onepluspad-2pro-macos/commit/1675322) · [FC 电量](power_candidate.py) · [两种供电与边界检查](../../y700_dual/test_power_telemetry.cpp) |
| 前摄 | 主路径使用校准后的 S5KJNS / GC08A8 源码，旧 SoC 用例保留在 camera_reference。前摄已交付帧后只允许一次额外的 100 ms 等待。保留原 DMA 目标，超时后隔离映射并单独关闭前摄，不释放接收侧资源。校准只读当前会话快照。 | [Elden f09cba5](https://github.com/chenyuhao0628/legion-y700-gen4-macos/commit/f09cba5) · [8 项场景](camera-wake.cpp) · `--camera-out` |
| 机内更新 | 更新及回退核对 APFS 根卷对应的 NativeRamBlock 整盘、ESP 驱动容量和包内 Data 种子。预检可核对扫描描述，校准只写新副本。 | [Elden 9778fb9](https://github.com/chenyuhao0628/legion-y700-gen4-macos/commit/9778fb9) · [本机命令和限制](../../y700_ota/README.md) |

## 从干净的 1.0.1 分支复验

[公开 CI](../../y700_ci/README.md) 包含历史 TM03、TM100 生成树、显示和主机回归。源码检出需保留历史提交 `7fd1e81`。完整 CI 还核对自 `e43bd75` 以来的用例登记，并对照上游显示、面板白点和竖屏编码。以下命令均在仓库根目录执行，输出目录每次取新路径。

```sh
python3 -Bu y700_ci/run.py ../ci-101
```

单项运行时，S、T、M 分别为 [系统 c19de4b5](https://github.com/yzddmr6/onepluspad-2pro-macos/tree/c19de4b5)、[TurnipMetal 20f51840](https://github.com/yzddmr6/TurnipMetal/tree/20f51840) 和 Mesa 41040220 的本地检出。L 为旧显示参考 c5dee36，E 为板表参考 7852d82。使用绝对路径。

```bash
source_args=(--system "$S" --turnipmetal "$T" --mesa "$M")
lab=y700_turnipmetal/lab.py
python3 -Bu "$lab" "${source_args[@]}" --report-dir ../tm100-report
python3 -Bu "$lab" "${source_args[@]}" --legacy "$L" --elden "$E" --display-out ../tm100-display
python3 -Bu "$lab" "${source_args[@]}" --legacy "$L" --elden "$E" --fc-source-root ../tm100-source
python3 -Bu "$lab" "${source_args[@]}" --fc-votes-out ../tm100-votes
python3 -Bu "$lab" "${source_args[@]}" --objects-out ../tm100-gpu-objects
python3 -Bu "$lab" "${source_args[@]}" --peripheral-objects-out ../tm100-peripheral-objects
```

额外 Linux 测试使用 LLVM 21.1.8 静态开发库、Meson、Ninja、GCC/G++、libdrm、glslang-tools、Mako 等[上游依赖](https://github.com/yzddmr6/TurnipMetal/blob/20f51840/docs/TESTING.md)。编译器辅助进程遵守 JOBS 并发上限。软件 Vulkan 默认选择 256 位向量，以满足 mesh 回放的 8 路 SIMD 需求。此设置只作用于主机实验室。

```bash
JOBS=2 python3 -Bu "$lab" "${source_args[@]}" --backend-out ../tm100-backend
JOBS=2 python3 -Bu "$lab" "${source_args[@]}" --compiler-out ../tm100-air --llvm /usr/lib/llvm-21
```

## 尚需确认

- [目标输入](TARGET_REQUIREMENTS.md)中的 SDK、KDK、26C91 KC、共享缓存和正式驱动需要配套验证。该文件的旧图形提交仅描述历史基线，1.0.1 以本目录的 inputs.toml 为准。未提供可安装的系统镜像。不可将新版无线对象混入 26C62 镜像。
- 仅有内存模型无法确定真实功耗、显存压力恢复时间、长休眠配对保留、前摄画质或双屏切换表现。需在可恢复的目标板上分别核对。
- 主机 OTA 测试只操作模拟文件和临时 FAT 镜像。包识别和本机预检均不改变允许写入的版本集合。
