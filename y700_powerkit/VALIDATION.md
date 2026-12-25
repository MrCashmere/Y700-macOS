<!-- SPDX-License-Identifier: LicenseRef-MITNC-1.0 -->
# PowerKit 05 离线验收

2026-12-25 · 国行 TB322FC 16+512 GB · macOS 27.3 · I 0.14.9 / TurnipMetal 02

在 [04](VALIDATION-04.md) 基础上生成独立的 [05 候选包](../../turnip-build/TB322FC-TM02-PowerKit-05)。原版 TurnipMetal 02 的独立回读通过，01 至 05 每版各 20 项文件摘要通过。全程离线，未连接平板，未操作物理 ESP 或更改 UniXNU。以下结果来自主机测试和本地镜像，尚无实机启动记录。

## 反复深睡唤醒

[连续回放](test_repeated.inc) 调用构建使用的 coldSleep、coldWake 和 sleepScanoutPostResume。使用同一寄存器模型，在两种 AHB 时钟源下各完成 128 轮模拟掉电重建。每轮改变睡前两组中断使能值，模拟寄存器丢失，再重复投递唤醒。旧版和新版采用同一组 1,084 项检查。失败断言从 **34 项降至 0 项**，数字含两种时钟源的重复覆盖。

| 注入的故障 | 04 失败断言 | 05 的处理 |
| --- | ---: | --- |
| 唤醒时电源域、两路 PHY 或 PLL 状态读回全 1 | 10 | 在受测控制点识别总线失联，停止继续写入，保持画面提交暂停 |
| 入睡时总线停止或电源域反馈读回全 1 | 8 | 请求取消睡眠，跳过依赖同一总线的撤销操作 |
| 两路视频使能、活动区、总时序或中断恢复写入未生效 | 16 | [回读视频寄存器](patch_display.py) 并[核对中断](Resume.inc)，未确认时保持暂停，重入唤醒不重复写入，成功计数不增加 |

[显示回放](cold.py) 另通过 532 项双路扫描检查、128 组重复平台回调、4,000 个刷新相位、80 组不可读状态。触控重载 32 轮和接坞显示睡眠 200 次回放通过。arm64e 显示对象最大静态栈为 1,424 字节。模型使用合成供电、时钟和内存。真实寄存器可读性、时序容差、深睡驻留、唤醒首帧和耗电仍待平板测试。

## 充电器插拔与温控

- [输入切换](../y700_charge/BoardCharge.h) 保留切换批次报告的较低最大充电电流。后续读取超时不会放开写入。两口持续供电且轮流成为主要输入时，先丢弃可能混有旧值的首批采样，再用完整有效数据处理高温暂停和低电量接管。输入不稳定时菜单暂停切档和解除固件限充。
- [交叉故障测试](../y700_charge/test_pressure.inc) 覆盖双口下 36 组探针异常、12 次重连及 10 次唤醒与断链交错。46 °C 触发热暂停，43 °C 且电量降到 9% 时交回固件。电量回到 11% 时若温度仍为 43 °C，重新请求暂停。降至 42 °C 后退出热暂停。连接复位期间保留重试间隔。超过 2.5 秒或跨连接的应答即使早于超时处理到达也不能单独确认成功。
- [菜单](PowerStatus.h) 依据 EldenFirmwareProbeComplete 区分普通电池数据与当前连接六项固件探针。逐项超时、异常数值及超过 70 秒的旧数据均有回放。探针不全时若没识别到限制则显示未知，已识别的限制会标注数据不完整。单独回读确认 BATTMGR 关闭时，其他保护仍可能未知。
- 已通过 13 组原充电模型测试、[插拔和 OTG 回放](../y700_charge/test_hotplug.inc)、双口 806,400 种 PAN 到达组合，以及充电相关 3 个 arm64e 对象的导出符号核对。驱动无法识别没有事件且两次采样完全相同的瞬时拔插。实测温升、电流、旁路供电、控制器应答和菜单权限仍待验证。

## OTA 更新中断与自动回退

[ESP 驱动](../y700_esp/EspLease.inc) 在 UFS 传输或同步失败、控制器复位、Data 子设备掉电时撤销旧写权限。前一批传输未结束时限制新的授权。写保护状态通知失败时有独立的有限重试。[更新工具](../y700_ota/Live.swift) 修正最后刷盘或卸载时失去写权限仍报成功的问题，复查只读挂载、文件系统检查前后的卷状态和会话标记。卸载失败只在自建挂载点、模式和权限仍符合预期时重试一次，保留原错误。**即使更新报错，主文件也可能已切换。** 应先核对主备内容和卷状态。

[离线更新回归](../y700_ota/test.sh) 使用原版 TurnipMetal 02 和 01 至 05 各四档共 21 个输入，329 项检查通过。旧版镜像的基础格式检查不代表允许其作为新 OTA 目标。[计数回放](../y700_esp/test_lease.inc) 覆盖交接与健康清零记录各 65 个断写位置和 32 位序号回绕。

### 中断后读到了什么

[强制退出测试](../y700_ota/tests/powercut.py) 使用 04 full → 05 full，另以 04 safe 区分尚未轮换的备份。每个退出点在独立的 FAT32 测试镜像中强制结束进程，跳过 Swift 清理。只读重挂后核对主备及暂存内容，再用[固件回放程序](../y700_esp/firmware.py) 分别带入 0 至 4 次未确认的前史，共 25 个选择均符合预期。

| 退出点 | 主文件 | PREV | 主包两次未确认后 |
| --- | --- | --- | --- |
| 首次更新刚暂存新包 | 04 full | 尚无 | 暂停自动引导 |
| 新旧包均已暂存 | 04 full | 04 safe | 尝试 04 safe |
| PREV 刚替换 | 04 full | 04 full | 尝试 04 full |
| 主包刚替换，尚未最终回读 | 05 full | 04 full | 尝试 04 full |
| 手动回退刚暂存旧包 | 05 full | 04 full | 尝试 04 full |

[跨版本往返](../y700_ota/tests/fat_image.py) 另测 04 full → 05 full → 04 full、回退中断重试、主包缺失或空白、损坏备份及重复回退。两组测试共 26 次挂载，含 13 次只读挂载。每次卸载后 fsck_msdos -n 均通过。全部临时镜像均已卸载并清理。

### 文件损坏与断电边界

旧版主机回放漏检了内核可解析但设备树损坏的启动包。新版加入本地固件的设备树解析、动态内存属性修改和数据槽检查。内存布局为合成数据，未读取设备 FDT 或个人身份文件。[4 KiB 损坏实验](../y700_ota/tests/sector_loss.py) 仅修改新建普通文件副本，保留原始长度。5 次清零注入均被随包工具的可信 SHA-256 校验拒绝。

| 故障 | 主机回放结果 |
| --- | --- |
| 主文件缺失、首块清零或设备树内存映射所在块损坏（偏移 114802688） | 若 PREV 完整，当轮尝试 PREV |
| 主文件内非空数据块清零（偏移 141471744） | 装载解析仍接受主文件。若连续两次未确认，才会尝试 PREV |
| 仅 PREV 设备树损坏 | 主包仍可选择，进入回退阶段时无法使用损坏的 PREV |
| 主备设备树同时损坏 | 两份均无法装载，不能自动恢复 |

匹配的引导器允许主包尝试两次、PREV 再尝试两次，均未确认时暂停。**自动回退只改变启动选择，不永久覆盖主文件。** 启动健康计数清零后，下一次仍优先主包。若需持久恢复应先核对备份再显式回退。

强制退出后主机仍会卸载并刷盘。测试卷为 512 字节扇区、4 KiB 簇。未模拟真实 UFS 掉电丢写、任意 FAT 元数据撕裂或实机固件启动。首次部署、主备同损、卷损坏或计数写入失败时仍需保留同机备份及外部救援路径。

## 构建结果

四档独立回读通过，共用 KC、Project、空 Data 种子及信任缓存。Data 逻辑容量 464630317056 字节。每档核对 138 个模块、30 个驱动、48 条版本依赖、Project 内 133 个文件与 23 个 Mach-O 身份、权限及签名。使用[隔离主机依赖](host/README.md)。构建日志保留原背光与显示代码的整型转换警告、hdiutil 弃用提示和 fsck_apfs 对普通文件路径的警告，APFS 容器最终检查通过。

| 配置 | BOOT.BIN 字节 | SHA-256 |
| --- | ---: | --- |
| safe | 168589100 | `c828b0135d333aedec8be4897f2ac074afd8ffc1a470a919bdbf188bf26b9a58` |
| charge | 168589100 | `d266d2766b9ade905177e9598024b8290dc48889bff5779bac0b22780ed56ac5` |
| panel | 168589100 | `25ce487fc88ff8864d98b92347f8860c589d6b6bbf2a052b3d13ee7a6a602ad6` |
| full | 168589128 | `e6bf2b87d84c839832b8ca9f4f13b113c5a8e5ccb5dfbe921d5c0c658415ef76` |

- KC `55257e4f68c3bf2aefcf814c40bcac58018b16abd704742762708ed09a986e9c`
- safe/EFI/DARWIN/erhai-sensors.pack `148e34ba1f05402b2ca592729e601a0461f9f20db86d127e71af19b07fd2c717`
- tools/y700-ota `1086bfbffe080e0f562176aff95cab7e4b395c511d0541c615bfbbb382cdd097`
- SHA256SUMS `8ee419283911e770e59ca13ea2249df0071ecadf8342fc0b7f8082b80577c44f`

## 复验

从本仓库根目录运行，构建另见[说明](README.md)。最后两条命令只挂载新建的临时镜像。不要将设备路径作为输入。

~~~sh
P=../turnip-build/TB322FC-TM02-PowerKit-05
Q=../turnip-build/TB322FC-TM02-PowerKit-04
A="$Q/full/EFI/DARWIN/BOOT.BIN"
B="$P/full/EFI/DARWIN/BOOT.BIN"
(cd "$P" && shasum -a 256 -c SHA256SUMS)
python3 -B y700_turnipmetal/lab.py --powerkit full --host-only
python3 -B y700_turnipmetal/lab.py --powerkit all --verify "$P"
bash y700_ota/test.sh ../turnip-build/TB322FC-TurnipMetal-02/EFI/DARWIN/BOOT.BIN ../turnip-build/TB322FC-TM02-PowerKit-{01,02,03,04,05}/{safe,charge,panel,full}/EFI/DARWIN/BOOT.BIN
python3 -B y700_charge/test.py --kernel
python3 -B y700_ota/tests/sector_loss.py "$A" "$B" "$P/tools/y700-ota"
python3 -B y700_ota/tests/powercut.py "$A" "$B" "$Q/safe/EFI/DARWIN/BOOT.BIN"
python3 -B y700_ota/tests/fat_image.py "$A" "$B"
~~~

[验收记录](../../turnip-build/TB322FC-TM02-PowerKit-05-checks) 中 baseline.log 是 04 在新增用例下的预期失败记录，scanout.log 和 host.log 为 05 回放。baseline-04.patch 仅用于将 cold.prepare 在新临时目录生成的三个显示文件还原到本轮开始时的状态。oldmenu.log 与 newmenu.log 是同一份不完整探针数据的前后对照。charge.log 包含最终双口状态断言。cut.log、sector.log、cross.log 分别记录退出点、4 KiB 损坏和跨版本回退。构建、独立校验及工具测试见 build.log、independent.log、ota.log。source.sha256 可从本仓库根目录校验相关源文件。
