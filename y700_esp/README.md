<!-- SPDX-License-Identifier: LicenseRef-MITNC-1.0 -->
# TB322FC 启动卷访问与限时写入

仅供 [TurnipMetal 02 PowerKit](../y700_powerkit/integration.py) 候选与[本机更新工具](../y700_ota/)配套使用。默认构建和原有 `--ports` 试链接仍不提供启动卷写入。首次安装带该驱动的启动文件需要另行验证的维护路径。不能在旧版上只装更新工具。

## 驱动怎样限制写入

- [分区识别](EspLayout.h)使用 NativeUfs 已校验 CRC、范围和重叠的 LUN 0 主 GPT。核对原厂分区名称与顺序、唯一标识、16 GiB userdata 以及相邻的 1 GiB EFI、8 MiB NVRAM 和 macOS 分区。ESP 边界按本机计算。发布前同时复核主备 GPT，布局不匹配时不发布 ESP，原有 Data 分区的访问规则保持不变。
- [块设备](EspDisk.cpp)通过 NativeRamBlock 中已有的板级电源初始化入口发布独立的 `EldenEspDisk`。保留本地 Y700Sdhc 的 TF 卡逻辑和 WriteBooster 的配置。发布发生在 TF 卡工作线程启动之前。设备只映射 4 KiB 扇区的 `macos_esp`，不映射其他分区。挂载点和设备号交给系统分配。系统盘未正常恢复到可写状态时不发布该设备，发布后若 Data 状态降级，后续写入也会被拒绝。
- [写入租约](EspLease.inc)默认关闭。申请和续期时重新读取主备 GPT，核对表头、条目 CRC 与启动记录，并检查启动计数已清零。UFS 和 Data 盘都必须已进入工作状态。Data 盘先于 UFS 挂起时立即撤权，即使系统随后取消休眠也不会自动恢复授权。驱动停止同样会撤权。
- 设备在写保护状态改变时通知存储栈。正常续期不重复通知，复查期间若原租约到期则续期失败。通知出错时另用定时器安排重试，间隔 100 毫秒，每次状态变化最多发出三次通知。此机制不会推迟租约到期。通知函数返回成功也无法证明 IOMedia 已更新。更新工具仍需核对状态，内核在写入时直接检查时钟和租约，无需等待通知送达。
- 块设备按最多 64 个扇区分批传输。写入在块设备、相对范围、UFS 写函数和最终命令处分别检查，限定 LUN 0、WRITE(10) 和强制落盘标志 FUA。ESP 不允许 UNMAP。每个写请求绑定受理时的租约，续期保留这个标识。重新申请后，旧请求的后续分批会被拒绝。已提交的读写或缓存刷新命令仍可完成，命令结束前不能重新申请。
- UFS 控制器进入恢复流程、ESP 读写或刷新缓存发生传输错误时，立即撤销原租约。检测到设备不可用或 Data 状态降级也会撤权。恢复后必须重新申请，旧租约不能续用。已提交命令返回错误时，无法确定数据是否全部落盘。
- 租约对整个 ESP 设备生效，不能隔离并发访问同一设备的其他特权进程。更新工具负责独占、验证旧件与新件、仅更换允许的文件、同步、回读、卸载和撤销。更新期间请勿运行其他磁盘工具、强制休眠或断电。文件改名与缓存同步不能保证 FAT32 在任意断电时都能恢复。

## PK03 租约接口

两个系统控制项读取时均返回剩余秒数，向上取整，0 表示只读。写入需要 root 权限。

| 系统控制项 | 写入行为 |
| --- | --- |
| `machdep.elden_esp_rw_lease` | 1–180 秒申请新租约。已有租约或旧命令仍在处理时返回 `EBUSY`。写 0 撤销 |
| `machdep.elden_esp_rw_renew` | 1–180 秒续期。租约到期、休眠撤销或调用过程中被替换时拒绝，不能创建租约。写 0 无效 |

PK02 只有第一个接口。升级期间使用新版更新器时，旧内核只申请一次 180 秒，剩余不足 30 秒时停止提交。不能把用户态“读到剩余时间”作为原子续期的依据，读取后系统可能已经休眠。

## IORegistry 属性

属性在 `EldenEspDisk` 服务上。写入租约剩余时间需单独读取系统控制项。

| 属性 | 含义 |
| --- | --- |
| `Y700EspProfile` | 编译接口标识 `TB322FC-TM02-v1`。具体硬件还需核对运行时固件和分区 |
| `EldenEspFirstLba`、`EldenEspBlocks` | ESP 起点与扇区数 |
| `Y700NvramFirstLba`、`Y700NvramBlocks` | 启动保护分区起点与扇区数 |
| `Y700MacosFirstLba`、`Y700MacosBlocks` | 系统分区起点与扇区数 |
| `Y700DiskBytes` | 当前引导中 Data 种子的逻辑字节数。与升级文件的种子容量必须一致 |
| `Y700GuardValid`、`Y700BootAttempts`、`Y700MacosAttempts` | UFS 根盘初始化时读取 BGRD 两槽。要求 CRC 和保留字段正确，序号相邻且与槽位置一致，计数变化符合 Darwin 交接。后续清零时，快照保持不变 |

[DarwinLoader](../y700-macos/boot/darwin/DarwinLoader.c) 在退出固件服务前记录引导尝试。驱动在发布根盘就绪信号前取一次快照。单槽损坏时固件仍可能依赖另一个槽启动，更新器会拒绝写入，避免把上次成功启动的计数当作本次。申请与续期还要求原交接记录保持不变且另一槽是紧接着的全零记录，包括 32 位序号回绕。清零可以由登录窗口的健康确认服务或 [ErhaiBootMailbox](../y700-macos/drivers/common/boot-mailbox/ErhaiBootMailbox.cpp) 的其他授权操作触发，仅凭清零无法证明硬件稳定或所用镜像身份。

[安装器](../y700-macos/tools/installer/main.py)将计数分区清零。[boot_guard_store](../y700-macos/boot/guard/boot_guard.h) 从槽 0、序号 1 开始交替写入。槽 0 持有奇数序号，槽 1 持有偶数序号，`UINT32_MAX → 0` 仍符合此规则。交换两个完整槽时 CRC 可能仍有效，更新器会拒绝授权。

首次正常引导预期两个计数均为 1。连续两次主文件引导均未确认时，[固件策略](../y700-macos/firmware/boot-manager/BootHandoff.h)选择 `BOOT.PREV.BIN`。依次尝试主文件两次、备用文件两次时，`boot_bin/macos` 为 `1/1 → 2/2 → 2/3 → 2/4`，之后菜单暂停 macOS 自动引导。主文件在退出固件服务前就加载失败则可直接进入备用文件，第一次交接可能为 `2/1`。没有备用文件时，两次未确认即暂停。

**回退只影响当次选择。** 备用文件启动成功并清零后，下一次引导仍先尝试主文件。固件不会自动用备用文件覆盖主文件。DarwinLoader 忽略交接计数写入错误，固件也没有向此驱动提供所选映像的摘要。即便观察到 `1/1`，也无法据此证明当前磁盘上的主文件与实际启动的字节相同，更不能据此判断可以安全丢弃唯一可用的备份。

## 离线验证

从仓库根目录使用 Python 3.11+、C++17、Git 和 ASan/UBSan。可选的 arm64e 编译另需已有项目的 Apple SDK、Clang 和 LLVM 工具链。

```sh
python3 -B y700_esp/build.py
PATH="$PWD/../bin:$PATH" python3 -B y700_esp/build.py --kernel
```

主机测试使用内存中构造的 GPT、启动保护记录和块设备，复用 [NativeUfs 测试](../y700-macos/drivers/soc/ufs/tests/)与固件交接函数。覆盖主备 GPT 损坏、错误布局、连续失败回退、旧启动计数、跨代清零、TF 工作线程启动失败、Data 降级、休眠取消、续期时休眠并重新申请、通知重入、到期撤销、命令边界、跨租约写入、短拷贝和分批失败。编译检查覆盖 NativeUfs、EldenEspDisk 与带发布调用的 Y700Sdhc。集成阶段对比原有接口和认证重定位，并检查两个块设备类的虚表。以上均未访问平板。设备枚举、IOMedia 通知时序、FAT 挂载、实际落盘、启动计数和故障回退仍需实机验收。

### 对已解出的 FAT 快照回放固件主备选择

[firmware.py](firmware.py) 从本地源码抽取 `ReadBundle`、`ParseKernel`、`AdtNode` 和 DarwinLoader 的动态内存属性更新逻辑，按 [boot-stage-darwin.py](../y700-macos/tools/boot-stage-darwin.py) 处理架构标志位和内存窗口大小检查。[主机测试程序](firmware.c) 使用普通文件替代 EFI 文件接口，调用启动策略和计数函数，模拟 DarwinLoader 在主文件读取、内核或设备树解析失败时重试备用文件。它只读给定目录，不挂载映像、不运行其中的程序。合成测试由上面的构建命令自动执行。

```sh
tmp="$(mktemp -d)"
python3 -B y700_esp/firmware.py --build "$tmp/replay"
for n in 0 1 2 3 4; do
    "$tmp/replay" "$snapshot/EFI/DARWIN" "$n"
done
```

`snapshot` 指本机已解出的快照目录。每次执行独立模拟前 `n` 次未确认启动，按先主文件两次、后备用文件两次构造前史。当前轮再按目录实际内容选择。JSON 中 `primary`、`previous` 为 `valid`、`invalid` 或 `missing`。`selected` 为文件名或 `paused`（暂停自动引导）、`unavailable`（两文件都缺失）、`failed`（未能装入文件）。`boot_bin` 和 `macos` 为本轮交接或失败返回后的计数。

这里的 `valid` 覆盖文件长度、读取、内核 Mach-O 解析、ADT 结构和载荷所需的 `PackedRAMDisk`、`TrustCache` 槽位。回放使用合成内存布局，不读取实机 FDT 或个人 `IDENTITY.BIN`，不验证载荷内容、实际内存分配、设备初始化或系统能否进入桌面。

另用真实双槽读写函数分别中断交接和健康清零记录写入，遍历 0 至 64 字节的全部 65 个前缀长度。模型只覆盖固件使用的 64 字节记录，不模拟 4 KiB 扇区的任意损坏或 UFS 硬件掉电行为。

参考 [Legion 补丁 07](https://github.com/chenyuhao0628/legion-y700-gen4-macos/blob/63bb0b66/patches/v0.15.0-elden/07-haptics-camera-ota-ufs.patch) 的 ESP 与租约部分。见[来源许可](../LICENSES/legion-y700-gen4-macos.txt)和[本地 UFS 许可](../y700-macos/drivers/soc/ufs/LICENSE)。
