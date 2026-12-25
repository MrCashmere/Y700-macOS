<!-- SPDX-License-Identifier: LicenseRef-MITNC-1.0 -->
# PowerKit 01 离线验收

2026-12-25 · 国行 TB322FC 16+512 GB · 本地 I 0.14.9 驱动与 TurnipMetal 02 图形栈 · macOS 27.3

**已通过主机测试、arm64e 链接、候选文件独立复核和临时 FAT32 文件更新演练。没有操作平板。** 测试结果仅对应以下版本，不能据此宣称已达到秒醒、实现物理旁路或在真实故障中成功回退。

| 包 | BOOT.BIN 长度 | SHA-256 |
| --- | ---: | --- |
| safe | 168585020 | `4db72dbacf9a7d7a8cbdbdc85bb216a81bd2b1419f3613c42b6f1d1f898a9b94` |
| charge | 168585020 | `65c32578c4355c5bdc90f0999b44d7b8c7b035a6e327c17fbb60ab0dccb0da25` |
| panel | 168585020 | `409f2c40792fb70669d967a05665c27f00847dde5da44f8bc6cd2dc90ca3c609` |
| full | 168585048 | `43359e231d5e42132f559a5bb661565e7cf7e16a731312266b4e0ac483f3f5df` |

四档使用相同的 KC，SHA-256 为 `8a4c7995714a45dae10e5ad9aad6f9d560d3137dea3f9faccfb79cbea8674b12`。传感器文件 SHA-256 为 `148e34ba1f05402b2ca592729e601a0461f9f20db86d127e71af19b07fd2c717`。打包的 OTA 工具与第二次独立编译结果逐字节一致，SHA-256 为 `bef8cb6cec8642b7ea9047fd7d0fd9359af3a3dbe52642f69065f92f1768ecef`。完整目录清单 SHA-256 为 `b0e364e3142b4bab14c48b6ebc8da037cf5aa50a4fedc7878d60def05ca7ff48`。系统逻辑容量固定为 464630317056 字节。另一种容量的机型不可混用。

## 已验证

- [面板](cold.py) 在真实冷恢复模板上运行 202 项检查，包含双路命令、断电重建、PLL 失败、重试和持续失败。最大静态栈 1424 字节。触控工作线程通过 32 个恢复周期，接坞模型通过 200 次显示睡眠。
- [充电](../y700_charge/README.md) 通过供体 13 组与本地 6 组测试，覆盖控制台身份、双口、低电、温度回差、原始上限、关机恢复、固件二次探测和回读。菜单测试另查温度单位、不可用状态及解除条件。
- [ESP](../y700_esp/README.md) 通过 GPT 主备校验、越界拒绝、租约、休眠撤权、分块和失败场景。UniXNU 引导策略模拟了连续失败、备用加载与确认。
- 四组独立回读均保留 138 个模块的 ID 和可执行状态，包含 30 个板级驱动和 48 条版本依赖。新增一条触控至平台 SMMU 依赖。每组核对 Project 内 133 个文件、23 个 Mach-O 身份、签名、权限和三层 Apple 信任缓存。旧 TurnipMetal 02 仍通过原回读检查。
- [OTA](../y700_ota/README.md) 对原版和四个新包运行 89 项离线检查。原版只通过基础检查。另用全尺寸 safe 和 full 在新建的 1 GiB FAT32 镜像上调用生产 Transaction 代码，先升级，再卸载重挂只读校验，再回退，最后再次只读核对。全部四次卸载后 fsck_msdos -n 通过。使用合成身份，没有连接目标机或向实际 ESP 申请租约。
- 原主机 Unicorn 在虚拟机读取 CTR_EL0 时收到 SIGILL，采用[隔离的主机依赖](host/README.md)。原 USB 等时传输测试未更改。I 版 KC 与固定基准一致。原有背光和显示代码仍有整型转换编译警告。

## 01 版当时的复验命令

以下是旧版记录。当前构建脚本和驱动已经更新，不应用于重新签发 01 包。

先按[构建说明](README.md)生成整套文件。从仓库根目录运行下列命令。最后一条命令仅操作新建的普通临时镜像，需要主机允许挂载。它只链接 OTA 文件事务及镜像校验代码，未链接真实设备操作代码。

~~~sh
P=../turnip-build/TB322FC-TM02-PowerKit-01
(cd "$P" && shasum -a 256 -c SHA256SUMS)
python3 -B y700_turnipmetal/lab.py --powerkit all --verify "$P"
bash y700_ota/test.sh ../turnip-build/TB322FC-TurnipMetal-02/EFI/DARWIN/BOOT.BIN "$P"/{safe,charge,panel,full}/EFI/DARWIN/BOOT.BIN
python3 -B y700_ota/tests/fat_image.py "$P/safe/EFI/DARWIN/BOOT.BIN" "$P/full/EFI/DARWIN/BOOT.BIN"
~~~

## 还需实机确认

1. 首次通过原维护路径部署 safe，在登录后核对旧功能、传感器、电池读数、原始 FCC 和 ESP 状态。启动器、逻辑容量或分区不匹配时保留原机布局。
2. 分开验收 charge 和 panel。测试回读与持续充电状态、内屏首帧、触摸首报、外接显示与断开恢复。解除固件限充会影响持久设置，仅在明确需要时使用。
3. 再测 full 的实际深睡驻留、待机耗电、唤醒延迟、解锁、背光和长时间循环。保留原有 CPU/GPU 热策略。电池控制阈值只作为附加保护。
4. 虚拟磁盘只提供 512 字节扇区，演练使用 4 KiB 簇。4 KiB 扇区镜像通过文件系统校验，但主机未能挂载。真实 UFS 的 4 KiB 扇区、动态租约、系统挂载、健康计数、两次未确认后真实启动 PREV 以及断电恢复仍待测试。保留可用的外部恢复路径。
