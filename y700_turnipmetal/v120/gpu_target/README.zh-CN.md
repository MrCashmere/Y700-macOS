<!-- SPDX-License-Identifier: LicenseRef-MITNC-1.1 -->
# TB322FC · G120 目标 GPU 开发门（不启用硬件）

**本模块没有运行物理 GPU，也不生成可刷驱动。** 它生成候选 S120 板级适配源码，编译真实 G120 核心接口与 A830 驱动单元，测量主机内存模型的行为，并把不具备实机证据的部分留在明确的门外。保持仓库默认 FC8、原电源/热、10-bit 和异步呈现策略，不更改生产配置。TB322FU 和各 SKU 是独立验收，不从型号或芯片 ID 推导。

## 真正改动及有效证据

- **板级预算。** 固定 S120 的 `Sm8750GpuBoard.cpp` 及原有 `sm8750_a830_memory_default()`：在供 FC 独立验证的**源副本**中，将已知的 WindowServer 预留固定为 **1536 MiB**（缺省亦如此）。显式传错预留、未知实存、超出板级建议的 cap、或不能留出普通客户端正预算时，在读取 SMEM 和启动设备前拒绝。G120 的 `GpuDevice::info` 对普通进程报告 `budget - 2*reserve`；另一个 `keptLocked` 只对尚未被渲染服务使用的预留进行准入保护。这两个量不是物理显存条或提前分配的内存。举例：12 GiB 的 9,216 MiB 建议上限给普通进程报告 6,144 MiB，16 GiB 的 12,288 对应 9,216；两者的独占预留都是 1,536。代码用实际物理容量计算，不以 512 GB 存储推测 RAM。
- **160 种预算场景。** 4 种容量读数 × 10 种 cap × 4 种预留配置，用原始与适配的板级表达式和 G120 真实预算函数体进行差分。147 个**有意策略差异**不是 147 个真实旧产品缺陷。原 FC 正常 boot 配置已传 1536；本轮让新的 S120 候选也不会因漏传而静默回到零。三个改坏源码的负例均被拒绝。主机边界用替代 IOKit 类型和锁外串行数据，未执行目标内核。
- **成对 ABI。** 核对 [S120 固定锁](https://github.com/yzddmr6/onepluspad-2pro-macos/blob/f54fbf6c57a8a744725562eb211d82712d6c9869/pins/turnipmetal.lock.toml) 要求 [G120](https://github.com/yzddmr6/TurnipMetal/tree/13d1782c909ceb9c2be45ab45d6e3fd8f5826193)，记录 GPU ABI、shader ABI、runtime 和 kernel 文件内容，不把整数 `GpuAbiVersion == 2` 当充分条件。32 组对编译自实际 `backend/kernel.cc` 函数的模拟服务结果测试涵盖 open、信息返回、长度、chip、trap；仅 1 组兼容，其余按实路径拒绝/关闭。CPU 端替代 IOKit 接口，不等于实际设备已通过授权或连接。
- **环队列及驻留。** S120 的 `A830Rings.cpp`、`NativeAdrenoRing.cpp`、`NativeAdrenoSmmuContext.cpp` 与 G120 的 Device/Residency/Scheduler/Space 共 **7 个**实际源单元编译为主机对象。真实 `NativeAdrenoRing` 和 `AdrenoPM4` 在内存模型中跑 **18 条轨迹、6038 次成功提交**，检查队列容量/忙、回绕和 fence 跳过零、提交与 CP 模拟完成分离、恢复后计数。模型没有调用寄存器读写，既不是设备 MMIO，也不是 GPU 计算成绩。另运行 G120 的可移植页表边界用例。没有用上游显式关闭 LSan 的 fake-kernel 测试冒充本模块通过。
- **目标机器码。** 可选 Clang **21.1.8** 将 FC 预算/ABI、S120 AdrenoPM4 和 G120 ArmSmmu4K 的三个单元实际编为 **5 个** macOS 最低版本 26.0 的 `arm64e` Mach-O `MH_OBJECT`。逐个检查目标、种类、版本与摘要。它们不需要 Apple SDK，不是完整内核、Metal.bundle 或已链接 kext；无发布或签署。
- **呈现证据。** `FcPresentedTrace.mm` 是为真实 Metal conformance harness 写的三项可选目标探针：commit 前注册、commit 后立即注册、观察到 layer 的 `presentedTime` 后再注册。每帧按一次 acquisition 的序号和 `drawableID` 分别记录 commit 开始/返回、command 完成、注册、独立轮询的 layer 报告、回调次数/身份/时间。不从同一回调制造独立“呈现”证据，不从媒体 API 的 presentedTime 推断像素实际扫描到屏幕；没有传感器的记录标记 `scanout=unobserved`。晚注册只描述观测，**不假设** Apple 保证补发；超时只能说明在该有限窗口未观察到。三项用例每项 16 次、逐帧至多持有一个 drawable，是定位工具，不替代原始 1000 帧压力用例、重复试验或带可见窗口的用户路径。Linux 上只运行共享观测分类的 **49 条**，不计作运行三项目标探针。

## 离线复现

准备固定、干净、公开授权的 S120/G120 checkout，Python 3.11+、Linux GCC/G++ 14 或兼容工具链。输出目录必须全新且在三棵源码树外。Linux 正式 CI 对原生可执行用例应开启 ASan/UBSan/LSan；禁用 LSan 的本机回放不是正式泄漏证明。编译对象本身不称为“运行了 sanitizer”。

```sh
V=y700_turnipmetal/v120/gpu_target
ASAN_OPTIONS=detect_leaks=1:halt_on_error=1 UBSAN_OPTIONS=halt_on_error=1 \
  python3 -B "$V/run.py" --system /src/system120 --graphics /src/graphics120 \
  --clang /usr/bin/clang-21 --out /tmp/fc-gpu-new
```

省略 `--clang` 时仍跑全部原生主机行为，但输出明确有 **0 个**目标叶对象。实际完整输出含 `receipt.json`、`source-files.json`、原始编译日志、引用许可和少量生成的板级/观察源，不含固件、机密或系统镜像。有相符且获准使用的真实 Apple SDK，才可额外传 `--sdk …/MacOSX26.1.sdk --sdk-settings-sha256 <独立可信摘要>` 给同一 Clang。仅给观察探针编译一份未链接对象，核对 SDK 前后完整性，不会自动安装、运行或上传。这个可选入口本次未在真实 SDK 上通过，因此不把它写为已验证目标编译。

## 为何物理 GPU 仍为 BLOCKED

1. 本仓历史 FC 候选引用的 `y700-macos/drivers/soc/gpu/erhai/ErhaiGpuInputs.h` 文件**自述来源是 OnePlus**；另份 `board/Sm8750GpuInputs.h` 自述 Xiaomi piano。能精确复现同一份头文件不等于独立测得 Y700 的 IRQ/OPP/资源。固定同板参考 [elden.dts](https://github.com/chenyuhao0628/legion-y700-gen4-macos/blob/472f716ea0d23f33dab997000d590eb0cd05a5b6/boards/elden/elden.dts) 给出型号与一些预留，但不是完整 GPU 输入表；[同板补丁](https://github.com/chenyuhao0628/legion-y700-gen4-macos/blob/472f716ea0d23f33dab997000d590eb0cd05a5b6/patches/v1.0.0-elden/06-gpu.patch) 的差分不是对整表的证明。不替换现行系统；**新候选**的板级 include 留为未提供的 `FcVerifiedGpuInputs.h`，而非默默退回参考机。还需要可合法使用且独立可追溯的匹配 FC 硬件表与厂商固件；不得复制个人设备校准/身份材料或关闭校验。
2. Apple SDK/KDK、实际系统构建、driver/firmware/KC 链和授权均未实证。不取用户设备或二进制，也不通过 host stub 把整个驱动包装成 target PASS。`--require-target` 显式返回 **3**，不创建输出。没有数据可据以启用真实 GPU、快充/超频、异步呈现或者外屏 10-bit。
3. 上游 [v1.2.0 的 371/372](https://github.com/yzddmr6/TurnipMetal/releases/tag/v1.2.0) 来自另一设备；失败观察是提交后注册的**通知**偶发缺失，不是实测 Y700 丢扫描帧。授权实机阶段应分别采集真实 renderer/board 身份、ABI 配对及显存行为、纹理/compute readback、同一 drawable 的独立屏幕显示证据、回调、睡眠恢复与负载。软件 Vulkan 271/271、候选的 6038 个内存提交、主机可执行和五个未链接对象均不能代替这些证据。
