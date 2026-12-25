<!-- SPDX-License-Identifier: LicenseRef-MITNC-1.0 -->
# PowerKit 02 离线验收

2026-12-25 · 国行 TB322FC 16+512 GB · 本地 I 0.14.9 驱动与 TurnipMetal 02 图形栈 · macOS 27.3

**已通过主机测试、arm64e 链接、候选文件独立复核和临时 FAT32 文件更新演练。没有操作平板。** 测试结果仅对应以下版本，不能据此宣称已达到秒醒、实现物理旁路或在真实故障中成功回退。

| 包 | BOOT.BIN 长度 | SHA-256 |
| --- | ---: | --- |
| safe | 168585020 | `13abdaad6860c6d810015e75ae99180f020f47d5b99818549dbc91206ab2a514` |
| charge | 168585020 | `324a434e0f23e7eb6c858c858bcd3300b5378a2febffcaa2d94c3e1c3e007208` |
| panel | 168585020 | `d1e8102df27aa6419b3d12f58bad8183b7aee49bb3813dadfb3b572618f39543` |
| full | 168585048 | `b0cbb4aad36d68b67985b604365a3fbfb11eae707d43b0a8cdd8bb2f424e6a4e` |

四档使用相同的 KC，SHA-256 为 `26173e31836a35d86bf1c93b27c358b70d59c41b7c667453e95c673567400ec3`。传感器文件 SHA-256 为 `148e34ba1f05402b2ca592729e601a0461f9f20db86d127e71af19b07fd2c717`。打包的 OTA 工具与第二次独立编译结果逐字节一致，SHA-256 为 `11bc36808695646399bda1c94c06ab684f1d7737e07c5f465ee91ec373e62d1e`。完整目录清单 SHA-256 为 `7cb8831f0610382c7205185bf89519ecdf765dc088422b445e7d93eb85ce0a30`。系统逻辑容量固定为 464630317056 字节。另一种容量的机型不可混用。

## 复现与修复

| 问题 | 离线复现 | 修复与复测 |
| --- | --- | --- |
| 60 Hz 唤醒误报失败 | 原检查等 12 ms，短于 16.67 ms 的一帧。1000 个等间隔模拟相位中 280 个失败 | [检查窗口](patch_display.py)调整为 20 ms。60、90、120、165 Hz 共 4000 个模拟相位全部通过。此结果不代表实机失败概率 |
| 无效寄存器读数被判定为运行 | 末次状态变成全 1，旧逻辑仍接受 | 检查控制、状态和计数使能寄存器。全 1、单路不动、恢复未确认和重复唤醒均已覆盖 |
| 面板恢复失败后仍放行提交 | 原路径只依据供电判断。撤销部分断电失败时还有机会重新启动引擎 | [恢复处理](Resume.inc) 在失败时保留暂停，禁止继续切刷新率或后台探测。仅在双路确认后增加重建计数 |
| 充电恢复过早确认 | 控制器应答成功后上限仍为零，或睡眠跨越一个采样批次 | [采样回放](../y700_charge/test_cycles.inc) 验证保留原始上限、按最旧读数判过期、要求新回读。菜单区分等待、未确认及已暂停 |
| 回退后再次升级覆盖备用包 | 同次启动先回退，再尝试轮换 PREV | [会话检查](../y700_ota/Live.swift) 在替换前登记，暂存未完成可重试。回退后阻止本次启动再升级 |
| 旧启动计数与权限状态不一致 | 计数仅余一个有效槽、续期时到期、休眠撤权或 Data 盘退化 | [租约实现](../y700_esp/EspLease.inc) 复核双槽交接及清零记录、主备分区表和电源状态，写权限变化时通知存储栈 |

[01 版历史记录](VALIDATION-01.md) 保留当时的产物摘要。01 目录本次逐项校验通过，未修改原文件。

## 已验证

- [面板](cold.py) 在真实冷恢复模板上运行 202 项检查，包含双路命令、断电重建、PLL 失败、重试和持续失败。最大静态栈 1424 字节。触控工作线程通过 32 个恢复周期，接坞模型通过 200 次显示睡眠。
- [充电](../y700_charge/README.md) 通过供体 13 组测试及本地协议、采样和工作线程回放，覆盖控制台身份、双口、低电、温度回差、原始上限、关机恢复、固件二次探测和回读。菜单测试另查温度单位、不可用状态及解除条件。
- [ESP](../y700_esp/README.md) 通过 GPT 主备校验、越界拒绝、租约、休眠撤权、分块和失败场景。UniXNU 引导策略模拟了连续失败、备用加载与确认。
- 四组独立回读均保留 138 个模块的 ID 和可执行状态，包含 30 个板级驱动和 48 条版本依赖。新增一条触控至平台 SMMU 依赖。每组核对 Project 内 133 个文件、23 个 Mach-O 身份、签名、权限和三层 Apple 信任缓存。旧 TurnipMetal 02 仍通过原回读检查。
- [OTA](../y700_ota/README.md) 对原 TurnipMetal 02 及 PowerKit 01、02 的八个新旧包执行 155 项离线检查。原 TurnipMetal 02 只通过基础检查。UniXNU 引导策略通过独立模拟。
- [FAT32 演练](../y700_ota/tests/fat_image.py) 使用本版 safe 与 full 的全尺寸文件、合成身份和 1 GiB 临时镜像。第一次在 PREV 替换完成后、主包切换前由回调注入中断，卸载后只读检查主备均保留 safe。接着执行正常升级和回退，各自重新只读挂载回查。最后在只读卷重复回退，确认没有申请写入。共六次挂载，卸载后的 fsck_msdos -n 均通过。此测试未模拟突然断电，未连接平板或请求真实租约。
- 原主机 Unicorn 在虚拟机读取 CTR_EL0 时收到 SIGILL，采用[隔离的主机依赖](host/README.md)。原 USB 等时传输测试未更改。I 版 KC 与固定基准一致。原有背光和显示代码仍有整型转换编译警告。

## 复验

先按[构建说明](README.md)生成整套文件。从仓库根目录运行下列命令。最后一条命令仅操作新建的普通临时镜像，需要主机允许挂载。它只链接 OTA 文件事务及镜像校验代码，未链接真实设备操作代码。

~~~sh
P=../turnip-build/TB322FC-TM02-PowerKit-02
(cd "$P" && shasum -a 256 -c SHA256SUMS)
python3 -B y700_turnipmetal/lab.py --powerkit all --verify "$P"
bash y700_ota/test.sh ../turnip-build/TB322FC-TurnipMetal-02/EFI/DARWIN/BOOT.BIN ../turnip-build/TB322FC-TM02-PowerKit-01/{safe,charge,panel,full}/EFI/DARWIN/BOOT.BIN "$P"/{safe,charge,panel,full}/EFI/DARWIN/BOOT.BIN
python3 -B y700_ota/tests/fat_image.py "$P/safe/EFI/DARWIN/BOOT.BIN" "$P/full/EFI/DARWIN/BOOT.BIN"
~~~

[相位测试](test_scanout.cpp) 可以单独与原版头文件编译来复现误判。该对照程序预期退出码为 1。修复版本由 lab.py --powerkit full --host-only 调用，预期退出码为 0。

~~~sh
d=$(mktemp -d)
/usr/bin/clang++ -std=c++20 -I y700-macos/drivers/soc/display/dpu -I y700_refresh y700_powerkit/test_scanout.cpp -o "$d/baseline"
"$d/baseline"
~~~

## 还需实机确认

1. 首次通过原维护路径部署 safe，在登录后核对旧功能、传感器、电池读数、原始 FCC 和 ESP 状态。启动器、逻辑容量或分区不匹配时保留原机布局。
2. 分开验收 charge 和 panel。测试回读与持续充电状态、内屏首帧、触摸首报、外接显示与断开恢复。解除固件限充会影响持久设置，仅在明确需要时使用。
3. 再测 full 的实际深睡驻留、待机耗电、唤醒延迟、解锁、背光和长时间循环。保留原有 CPU/GPU 热策略。电池控制阈值只作为附加保护。
4. 虚拟磁盘只提供 512 字节扇区，演练使用 4 KiB 簇。4 KiB 扇区镜像通过文件系统校验，但主机未能挂载。真实 UFS 的 4 KiB 扇区、动态租约、系统挂载、健康计数、两次未确认后真实启动 PREV 以及断电恢复仍待测试。保留可用的外部恢复路径。
