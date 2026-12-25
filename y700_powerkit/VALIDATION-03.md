<!-- SPDX-License-Identifier: LicenseRef-MITNC-1.0 -->
# PowerKit 03 离线验收

2026-12-25 · 国行 Y700 四代 TB322FC 16+512 GB · macOS 27.3 · 本地 I 0.14.9 与 TurnipMetal 02

本轮保留 [PowerKit 02](VALIDATION-02.md) 和 [PowerKit 01](VALIDATION-01.md) 的文件和记录，另建 03 候选。原 01、02 各自的清单和不含 PowerKit 的 TurnipMetal 02 回读检查通过。全程离线，未连接或更改平板。没有实机启动、真实电流、唤醒耗时或物理掉电测试数据。

## 深睡与唤醒

在 [双路寄存器回放](test_transition.cpp) 中，写入使能、引擎状态和帧计数可以独立失效。02 的 532 项检查有 12 项失败，03 在相同条件下为 0 项失败。检查数包含左右链路互换及重复回调，不代表独立故障数或实机概率。

| 异常 | 03 的处理 |
| --- | --- |
| 使能位未关闭，状态位已经下降 | 两路使能和状态均稳定后才确认停屏。深睡要求两路均由本次操作停止 |
| 停屏超时，撤销写入只恢复一路，或恢复使能后画面仍冻结 | [扫描状态机](ScanoutTransition.inc) 重新核对双路运行和帧进度。撤销未确认时保持暂停，取消睡眠，不向 GPU 发布已安全停屏 |
| 帧计数在唤醒后被禁用 | 保留睡前启用位。原来启用的计数器必须再次启用并有进展，允许正常计数回绕 |
| 唤醒前或停屏过程中读到全 1 的控制寄存器 | 中止后续写入，保留失败状态。只有帧计数值可以正常经过全 1。读取显示时钟前先检查上游 AHB |
| 睡眠取消、重复回调、单路失效 | [平台回放](test_platform.cpp) 直接编译构建时生成的睡眠和唤醒函数，用内存页代替硬件。128 轮重复进入、重复唤醒只各执行一次重建。供电失败和半屏卡滞不会放行后续提交 |

ASan、UBSan 下的 43 项基础扫描检查、202 项面板冷恢复检查、四档刷新率 4000 个相位及 80 组无效时钟或接口状态全部通过。arm64e 显示对象最大静态栈为 1424 字节。触控模拟覆盖 32 个恢复周期，接坞模型覆盖 200 次显示睡眠。无法确认恢复时会锁住画面提交与刷新率操作，可能需要重启。此策略仍需观察实物黑屏、背光、触控首报及待机电流。

## 充电保护

- [故障回放](../y700_charge/test_incidents.inc) 复现 46 °C 热暂停后控制器重连过早恢复电流。现在 46 °C 与 43 °C 均保持暂停，42 °C 才允许恢复。40–60% 模式从高位暂停后，在 55% 重连保持原状态，到 40% 再恢复。
- 覆盖缺失温度和端口读数、低电拔线、旧命令、迟到应答、链路反复重置和已恢复原值时的重复写入。保留失败重试间隔。供体 13 组单测、本地工作线程、协议和 arm64e 三对象检查通过。
- [菜单](PowerMenu.inc) 记录所示 BATTMGR 区间、服务 ID 和确认次数。确认后复读，并通过同一服务提交。[驱动](../y700_charge/BoardCharge.h) 在重采及发送前复核起止值。即使旧区间和新区间都合法，旧申请也不能解除新设置。联想专用保护继续只读。
- 同一连接内的 PBM 应答没有逐次请求编号，依靠串行发送和属性回读核实。未验证实机温控、旁路负载分配、断链恢复或关机时的电流。

## OTA 和自动回退

- [写入权限](../y700_esp/EspLease.inc) 区分首次授权和续期。休眠、Data 先挂起后取消睡眠或权限过期后，旧续期不能重新授权。分批请求不得跨授权继续写。[新版工具](../y700_ota/Live.swift) 在 02 内核上只申请一次 180 秒的权限，写入检查点余量不足 30 秒则中止。03 使用专门的续期接口。
- 缺失、清空、截断或超过允许镜像大小的主文件均可独立检查备份。超长主文件的识别仅限可读普通文件且长度不超过 ESP 容量。回退保留原 PREV。主备摘要已一致时不重复写入，仍需卸载后通过文件系统检查。
- 旧 TurnipMetal 02 及 PowerKit 01、02、03 的十二个候选共 13 个输入，通过 217 项 OTA 离线检查。原 TurnipMetal 02 只允许基础格式校验。UniXNU 主机测试和真实固件计数逻辑回放覆盖启动前加载失败及连续两次未确认后尝试 PREV。启动备用文件不会改写主文件。若登录窗口或桌面已清零，后续故障需要手动回退。
- [FAT32 演练](../y700_ota/tests/fat_image.py) 在全新 1 GiB 临时磁盘镜像内使用合成身份及完整启动文件。注入更新替换 PREV 后中断、回滚替换主文件前中断。重挂只读核实后重试，另测主包丢失、零字节、备份损坏及重复回滚。每轮挂载 16 次，其中 8 次只读，每次卸载后运行 fsck_msdos -n。驱动租约和 FAT 文件事务分开测试。虚拟盘为 512 字节扇区、4 KiB 簇，未验证实机 4 KiB 扇区、FSKit 动态权限或物理断电一致性。首次部署仍需已有维护路径和可用的外部恢复材料。

## 产物及复验

四档独立回读通过。保留 138 个模块标识与可执行状态、30 个板级驱动及 48 条版本依赖，逐档核对 Project 133 个文件、23 个 Mach-O 身份、签名、权限及信任缓存。四档共享内核集合、Project、空 Data 种子及信任缓存，系统逻辑容量为 464630317056 字节。原背光和显示代码仍有整型转换警告。主机使用[隔离的 Unicorn 依赖](host/README.md)。

| 配置 | BOOT.BIN 字节 | SHA-256 |
| --- | ---: | --- |
| safe | 168585020 | `a15fe0c381a3a7590075538c8611872459a9284856ad3e2b95bf17cc6ac5fc5c` |
| charge | 168585020 | `4b16d3aebc1591d622ae6b43341ae1a32f5d39f8a0026a296fbfcb5d52609644` |
| panel | 168585020 | `7adf70ab7898b13f960ca6bcc5e480a139de13d5ff5bf39773bfd8acfac1a16a` |
| full | 168585048 | `5b56984a5250005cc9a45d21c80cc6a7a44f7c971ba5f00cbb5c2b4c92f4b461` |

- KC `d4bb8e2f6b79df018ed24aa1609d7c66cf7d4feef8c59e69d4197f760ed77d63`
- safe/EFI/DARWIN/erhai-sensors.pack `148e34ba1f05402b2ca592729e601a0461f9f20db86d127e71af19b07fd2c717`
- tools/y700-ota `9c7114bb7015090299a0f1af8da1733c1e97ff7acd08556ed88de9e6691b39d8`
- SHA256SUMS `7a7cd00f78cf75da2040f7be7188c0cc53ae518cea5191466642ed029ac0df6b`

两轮虚拟卷演练分别使用 03 safe → 03 full → 03 safe 和 02 full → 03 full → 02 full。共 32 次挂载、16 次只读回查和 32 次卸载后文件系统检查通过。跨版本回退后的主文件和备份均匹配原 02 full 的 SHA-256。测试在文件操作边界抛出错误，未模拟硬断电。

从本仓库根目录执行。最后两条命令需要主机能挂载临时虚拟卷。新构建请按[构建说明](README.md)指定新目录，避免覆盖已有候选。

~~~sh
P=../turnip-build/TB322FC-TM02-PowerKit-03
Q=../turnip-build/TB322FC-TM02-PowerKit-02
(cd "$P" && shasum -a 256 -c SHA256SUMS)
python3 -B y700_turnipmetal/lab.py --powerkit full --host-only
python3 -B y700_turnipmetal/lab.py --powerkit all --verify "$P"
bash y700_ota/test.sh ../turnip-build/TB322FC-TurnipMetal-02/EFI/DARWIN/BOOT.BIN ../turnip-build/TB322FC-TM02-PowerKit-{01,02,03}/{safe,charge,panel,full}/EFI/DARWIN/BOOT.BIN
python3 -B y700_ota/tests/fat_image.py "$P/safe/EFI/DARWIN/BOOT.BIN" "$P/full/EFI/DARWIN/BOOT.BIN"
python3 -B y700_ota/tests/fat_image.py "$Q/full/EFI/DARWIN/BOOT.BIN" "$P/full/EFI/DARWIN/BOOT.BIN"
~~~

对照检查使用修复前保存的 02 扫描头文件，只给结果结构补充初值为假的 unsafe 字段，表示 02 在停屏失败时无条件解除暂停的行为，不改变其扫描处理。下列测试预期返回 1 并报告 12 项失败。修复后的同组测试由上述主机回归执行。

~~~sh
d=$(mktemp -d)
C=../turnip-build/TB322FC-TM02-PowerKit-03-checks
sed 's/struct Outcome {/struct Outcome { bool unsafe = false;/' "$C/SleepScanout-02.h" > "$d/SleepScanout.h"
/usr/bin/clang++ -std=c++20 -I"$d" y700_powerkit/test_transition.cpp -o "$d/control"
"$d/control"
~~~

[测试记录](../../turnip-build/TB322FC-TM02-PowerKit-03-checks) 中 baseline.log 记录对照组，scanout.log 包含补充的平台回调回放，host.log 为整套主机回归，fat.log 与 cross.log 对应上述两轮虚拟卷测试。复现用例与日志在本机单独保存，未打入启动镜像。
