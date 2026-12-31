# TB322FC · Gunyah 1.2 源码候选

**可以复现从引导设备树到驱动消息队列的传递，不能在 Y700 上启动 Linux 或 Docker。** 此模块不纳入默认板级加载表、镜像或安装流程；新服务在发起第一个 hypercall 或登记服务前拒绝启动，板级授权客体内存上限为 **0**。未调用真实 hypervisor、未写设备。Gunyah 是原厂 hypervisor，宿主通过 RM（资源管理器）与其通信；这不是实现 Apple Hypervisor.framework，更不提供虚拟 GPU、显示、嵌套或 x86 来宾。

## 哪一段是真正的源码适配

| 链路 | 做了什么 | 没有证明什么 |
|---|---|---|
| 本仓库中的引导源码 | 从 FC 基线 `4ab91a84` 取出其嵌入的 DarwinLoader、DarwinBundle、内存源。只给隔离导出的加载器源增加 RM 属性传递；不覆盖 FC 原来的内存计算、地址、供电或签名代码。FDT 迭代器来自 [S120](https://github.com/yzddmr6/onepluspad-2pro-macos/commit/f54fbf6c57a8a744725562eb211d82712d6c9869) 的固定文件，参考 [d291f86f](https://github.com/yzddmr6/onepluspad-2pro-macos/commit/d291f86f)。 | 未生成或证明 FC 目标加载器正在运行；未采集实机 FDT。 |
| DTB → ADT → consumer | 活 FDT 中须有唯一启用的直属 RM 节点；读两条独立 capability、两条支持的 SPI/触发型式，保留 64 位与字节序。通过真正的本仓 `darwin_adt_set_chosen_property` 写 FC 专用 `/chosen/fc-gunyah-rm-v1`。无有效描述时写零覆盖旧值。实际 Gunyah `Queues::decode` 读取结果。无硬编码 OnePlus IRQ/队列。 | 合成 DTB/ADT，不是 FC 的实机队列证据。此候选暂只支持常规上升沿 SPI；不能把未认识的类型当已适配。 |
| 接口、消息和退出 | 同一套 GunyahAbi 和用户接口源。重编原 `abi_host.cpp`：不同长度的分片/重组、异步通知打断回复、顺序与借出/共享编码；另测 FC MMIO read/write 的 1/2/4/8 字节与返回事件。驱动相应路径调用相同的 FC 辅助函数。 | 没有将一次函数调用说成 vCPU 实际调度。无 RM、真实 vCPU/WFI、PSCI、门铃、页表或数据盘 I/O。 |
| 客体内存与关闭 | FC 的逐 parcel 账本接到候选 `Memory::allocate/free`；RAM 和启动镜像、多个连接都占用同一限额。驱动以已有 RM 状态锁串行记账；关闭连接、归还失败时保留不确定分配，不能把它立即发还给另一个客体。XNU wire-level 检查、RM reclaim 和宿主 entitlement 保留。 | 不证明 RM 已回收物理页。用户态仍持有映射时，虚拟地址生命周期与 RM 记账不同。压力/休眠/并发负载未实测。 |
| krunkit、libkrun、来宾 EDK2 | 独立 `stack` 入口在三个锁定的公开提交上回放真实补丁序列，并交叉核对来宾固件基址、DRAM、DT 起点与 doorbell 数。保留原 Gunyah Rust 源和三方锁。 | 未编译目标 dylib、krunkit、KEXT 或 EFI，不宣称固件可启动，也不从 XML 中存在 entitlement 推断系统会认可该程序。 |

**内存界限：** 上游的“16 GB 约 8 GiB 给所有 VM 使用”不是 FC 结论。候选的计算函数取经板级证明的总上限与可授予区间（扣除额外宿主保留、WindowServer **1536 MiB**，向下按 2 MiB 对齐）中较小者。没有实际获准的 FC 上限即 0；输入不得把已扣除的显存再扣一次。上游三方制品的权限、目标系统的签名/entitlement、运行时允许的 guest 资源需要分别验证。

## 重现（Linux 主机，无设备）

在独立完整源码仓运行，S120 指向上述干净提交。不自动联网，不编译/运行任何来自用户提供镜像的程序；所有输出需在源码树以外的全新目录。需要已有的公开 Git 对象、Python 3.11+、git、C11/C++17、pthread、ASan/UBSan。默认启用 LSan，正式 GitHub 环境不允许关闭。

```sh
python3 -B y700_turnipmetal/v120/virt/run.py host \
  --system /path/s120 --out /fresh/fc-virt-host
python3 -B y700_turnipmetal/v120/virt/run.py stack \
  --system /path/s120 --krunkit /path/krunkit --libkrun /path/libkrun \
  --edk2 /path/edk2 --out /fresh/fc-virt-stack
```

`stage` 仅导出源，不编译。源哈希、输入针脚、模块 SHA/树和本次状态见各目录的 `receipt.json`。部分克隆应提前补齐对应普通 blob；执行阶段禁用 Git 网络和 lazy fetch。注意：此处的 `fc-source` 是给固定嵌入树的源覆盖层，`source` 是基于 S120 的驱动/用户态候选；均不是完整可安装工具链。不要把导出目录放回默认构建流程。

**本地实测：35/35 个命名核验**，包括一个真实上游 ABI 测试程序（其内部断言不拆成新增轮数）。阳性输入不仅检查“能解析”，还把合成设备树写入已有/新建 ADT 属性后，再用驱动源码解码并逐值比对。验证禁用父/子节点、两项冲突描述、未获准的资源上限、RAM+镜像+并发客体容量、未确认回收、容量不足时 ADT 保持不变。本机 LSan 首次报告 ptrace 后无法启动；显式 `FC_VIRT_LOCAL_NO_LSAN=1` 的本机复跑是 ASan/UBSan，不能充当 hosted LSan。不要用工具状态或通过条数推断有 VM 执行过。

独立的补丁复核：krunkit `5e227fa8` 没有补丁，libkrun `c4d283c2` 的 **5/5**、来宾 EDK2 `13e8adac` 的 **3/3** 均实际应用到固定源，而非仅检查文件名。在应用后的源中，用户态与固件的 ARM64 来宾固件起点均为 `0x40200000`，RAM 与初始 DT 起点均为 `0x80000000`；32 个虚拟 doorbell 与驱动上限相符。上述是**来宾地址**，不是 FC 的物理内存地图。此源栈是用户态前置条件，不需要替换默认 FC 键盘、显示、GPU 或功耗策略。

## 实机之前仍缺的证据

1. FC 原厂环境中由当前固件提供的 RM 可用性和活 DT 拓扑证明（不含设备身份），先验证所用加载器，不能套用 FU 或 OnePlus 固定值。
2. 对应的合法 Apple SDK/KDK 和可验证的目标接口/所有权，按系统已有权限模型验收；受支持工具链、真实授权二进制／凭据不在本仓中。不能放宽 entitlement 或平台验证来替代这一项。
3. 12/16 GB 各自可授予预算、宿主和显存保留、运行时压力与回收权属，证明后才讨论开放候选；存储容量不是可用内存的替代证据。
4. 在独立、明确另行授权的目标环境，先验证可退出的最小 ARM64 来宾及 idle/stop/kill/多 VM，分别验证 guest I/O、唤醒、归还，再谈持久化 guest、网络和容器。当前均 **BLOCKED / NOT RUN**。本工作没有接触平板、签名、刷写、发布或启动来宾。

来源保留原始 `LICENSE`、`NOTICE`、SPDX 及上游三方补丁；本地新增文件标为 LicenseRef-MITNC-1.1，不改变上游授权。
