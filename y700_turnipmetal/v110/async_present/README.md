<!-- SPDX-License-Identifier: LicenseRef-MITNC-1.0 -->
# 1.1 可选 SDR/FC8 异步呈现实验

**仅为可独立复验的源码实验，不是已验过的 Apple Metal 运行时。** 现有 `formats/` FC8 配对路线及默认用户态不改，不启用 RGB10 或修改 DPU。不要把本实验混入 RGB10 输出、历史候选或正式安装包。

## 精确源与真实消费者

| 边界 | 来源 / 实验 |
|---|---|
| 原 FC8 carrier | 现有 `../formats/materialize.py` 从 [1742d13](https://github.com/yzddmr6/TurnipMetal/tree/1742d13b3c60e24b8de0e1f117b74b914a2fe15b) 导出；FC Metal4 range/descriptor 及 memoryless 源均保留。 |
| 原始异步变更 | [ade33df](https://github.com/yzddmr6/TurnipMetal/commit/ade33df5b56ad145a64df4a7e13c2f2c9304c161) 的三处生产文件（`driver/CommandBuffer.h`、`driver/CommandBuffer.mm`、`driver/Queue.mm`）和 `tests/conformance/cases/CommandBuffers.mm` **整文件**精确替换；校验 ancestry、变更集合及实际 FC8 落盘字节。拒绝错版本/混合源。 |
| FC 独立补强 | 上游 `presentDrawable` 的基类注册不再屏蔽调度标记；但 `encodeSignalEventScheduled` 调用 `super addScheduledHandler` 绕过本类 override。该函数在**原注册之前**也写 `_hasScheduledHandlers=true`，不修改 block、共享事件含义或同步等待。在同队列只有真正无 handler 的工作保留同步快路。 |
| 不要换接口 | `Queue.h`、`Submissions.{h,mm}`、`Retirement.h`、`MetalSPI.h` 与相关 ABI 头、`SurfacePixels.h` 校验字节不变；不拼入 RGB10 的 surface/consumer。 |
| 生产者→消费者 | `Submissions::submit(Batch&,start)` 按批次调用 `wasSubmittedAs` 后才将 work 放入真实 `Retirement`；`CommandBuffer::_value` 先赋值，再 `Queue::tellScheduled`。有 handler 使用 serial dispatch；`Submitted::finish` 区分 refusal、未达 timeline 的失效及 fault 区间，`finishWithError` 等待 scheduled 后才做 recording retire；`waitUntilCompleted` 不绕过既有 queue value 等待。 |
| 许可证 | 精确保留 upstream 版权、许可证与 NOTICE 及导出的现有 FC 声明；本目录新增测试和适配归 FC。 |

## 主机验收

```sh
ASAN_OPTIONS=detect_leaks=0 python3 -B y700_turnipmetal/v110/async_present/run.py \
  --graphics110 /path/to/turnipmetal-1.1.0 \
  --out /tmp/fc-async-verified-source
```

要求本地固定 1.1.0 Git 历史、Python 3.12+、C++20 和 ASan/UBSan。禁自动获取 Git 对象。输出目录必须不存在且不属于两个源码仓库；只有全部检查通过才在新路径发布临时生成树，另有机器可读 `async-result.json` 与逐文件 SHA。原始/生成/对照树均不直接改 Git checkout。宿主机上的测试不运行 Apple 服务，不打开设备。禁用 LeakSanitizer 的测试不算泄漏证明。

- 三组真实参与路径：基线、上游 ade33df、FC 事件补强。直接抽取上述方法的函数体（包括 coalesced submission、explicit submit-and-wait、wasSubmittedAs、tellScheduled、finishWithError、waitUntilCompleted、注册和 Submitted 的错误路径），仅适配 ObjC 消息/blocks/错误对象与系统边界为 C++；**不是完整 ObjC++ ABI 或 ARC 测试**。
- 每组 1000 个带 drawable 的提交，控制 executor 在客户端注册后才运行，旧版丢失 1000 个通知，新版两组全部回调。每组 2000 个 command/drawable weak 句柄，验证排队期间持有及送达后释放。保持无 handler 快路径、FIFO、持有客户锁时回调不在提交路线执行。
- 公共 Retirement C++ 实现直接参与实际抽取的 completed 等待路径，覆盖零值拒绝、前一工作先完成、fault 属于/不属于该 work 的区间、device lost、重复 drain；另从相同 pin 编译运行原始 `tests/retirement.cpp`（20 × 3000 并发完成＋其他确定场景）。留意这些拒绝及 GPU lost 都在**主机模型**，不是外屏断开或真实 GPU 故障测试。
- 只在临时源码副本上变异，分别去掉 FC 直接事件标记/令有 handler 的队列同步完成，要求回放以对应行为矛盾拒绝。不修改实际发布源。

### 为什么仍然阻止目标启用

**可证伪，而非掩盖未知。** worker 在 enqueue 后可能立刻执行，因此 `dispatch_async` 将工作移出提交线程，并不逻辑保证 `commit` 已返回、用户再注册 `addPresentedHandler` 已成功。按一个拒绝已呈现 drawable 晚注册的边界模型，三组在 eager executor 的 64 个例子仍全部丢失。若 Apple 基类直接注册而不走 virtual override，三组各有一个未被标记的呈现通知。显式 `submitCommandBuffer` 在同一 serial executor 上等待后续 work 的 scheduled handler，三个版本都可能等待自身；模拟用明确 would-block 报告，而不是故意死锁或跳过生产等待。

必须使用匹配、合法可用的 Apple 框架和实际 driver 在 FC 独立验证以下事项，不能由本报告推断：

1. 原 upstream `commands.presented-handler-after-the-commit` CAMetalLayer 1000 帧；注册与 commit 的真实先后时序、已呈现 drawable 的晚注册语义。
2. scheduled/completed callbacks 的 ARC/block/command queue 生命周期、queue 释放与 abort/device-remove/late completion；主动 submit-and-wait 或 callback 内 wait 不在同一 executor 上死等。
3. FC ABI2 VBL timestamp → relbuf → frame completion、光标合并、内屏/DP 各自 wake 和拔线 drain；不同代际迟到回调不伪称实际 present。当前未验证这条实际产品路径、未开启实验默认。

因此 `--require-target` 对正确固定输入明确返回 **3 / BLOCKED**，**不产生输出目录、源码发布、成功收据或目标二进制**。错 pin/缺对象不是 BLOCKED 成功，须按输入错误拒绝。
