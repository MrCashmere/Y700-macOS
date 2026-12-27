<!-- SPDX-License-Identifier: BSD-2-Clause-Patent -->
# UFS 完成回调投递 A/B

在仓库根目录运行主机实验。

```sh
python3 -B y700_perf/ufs_delivery/test.py
```

A 使用本仓库 `y700-macos/drivers/soc/ufs/UfsAsyncQueue.h`，以 `e1020c3106948166463738fe5f19747bd3a8144a` 为基础，包含下述 IRQ 栈改动。脚本校验该头文件的 SHA-256 后，在另一份临时副本上构造 B。两组均以 ASan 和 UBSan 编译，复用 `tests/async_queue.cpp` 的原始套件、模拟寄存器和端口。脚本不修改驱动、镜像、WriteBooster 或启动参数。

`NativeUfs.cpp` 中 `hostDeliverCompletions` 调用 `drainCompletions`。A 每执行一个回调都重新获取 IRQ 锁查询下一项，包括最后一次空查询。B 在队列空与非空之间切换时，在锁内用 release 写入一个布尔值。回调返回后用 acquire 检查它，空队列可提前退出。每个工作线程首次进入和每次实际出队仍须加锁，每次只取一项并在释放锁后调用。回调期间的新中断仍会安排投递，实验不改变直接唤醒、超时或恢复流程。

单工作线程按逆序完成，夹杂 OCS 错误，测试每轮集中投递前已就绪的回调。下表只统计 128 轮 `drainCompletions` 内的 `lockIrq` 次数，排除提交、中断和独立的空队列检查。

| 每轮就绪项 | 回调总数 | A | B |
| --- | --- | --- | --- |
| 1 | 128 | 256 | 128 |
| 16 | 2048 | 2176 | 2048 |

测试还检查环形队列回绕、逐项顺序、状态、时钟计数、回调嵌套取件和槽位复用。四线程用例让所有工作线程进入回调后再补入其余 27 项，重复 32 轮，验证每个上下文只调用一次。原套件覆盖超时、重排队、致命错误和恢复失败。多线程下各回调返回的顺序不作约束。

这里的就绪项数与 [普通文件随机读](../ufs_read/README.md) 的并发数分开统计。锁计数未计入新引入的原子访问成本，模拟端口也没有复现 XNU 的工作调度与中断屏蔽。进入任何设备候选前仍需验证并发可见性、线程唤醒合并和待机恢复，再通过同机对照评估 IRQ 到回调的耗时、4 KiB Q1/Q16 读取的 IOPS、p95/p99、CPU 以及传输错误。

## IRQ 栈与恢复回调

`finishRecovery` 在自己的栈帧内保留失败回调，解锁后先唤醒直接等待者，再同步调用这些回调。两组都在首个失败回调返回前让另一线程启动并完成下一次恢复，验证前一批回调、已就绪的普通回调和仍可能被 DMA 使用的缓冲区标记互不干扰。

[栈探针](test_stack.cpp) 单独以 `-O2 -fno-inline` 编译，从同一个函数直接调用 `lockIrq`，再经队列调用它，用两次帧地址之差测量队列入口占用。IRQ、超时、启动恢复各自的栈帧都应小于一整批 `kUfsMaxSlots` 个 `UfsAsyncCompletion` 的大小，结束恢复作为对照。这个主机回归测试不能推断内核 IRQ 的可用栈空间。

Origin: [yzddmr6/onepluspad-2pro-macos](https://github.com/yzddmr6/onepluspad-2pro-macos) 的 `drivers/soc/ufs/UfsAsyncQueue.h`，BSD-2-Clause-Patent。采用 cyq1017 的 [b2f0c9d](https://github.com/yzddmr6/onepluspad-2pro-macos/commit/b2f0c9d42a7ab1ee8aceee57a71652a08f25edee) 和 yzddmr6 的 [0cca495](https://github.com/yzddmr6/onepluspad-2pro-macos/commit/0cca49541d4a4e355869a9c88eccd03005206d12) 中该文件的改动。
