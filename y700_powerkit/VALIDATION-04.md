<!-- SPDX-License-Identifier: LicenseRef-MITNC-1.0 -->
# PowerKit 04 离线验收

2026-12-25 · 国行 TB322FC 16+512 GB · macOS 27.3 · I 0.14.9 / TurnipMetal 02

从 [03](VALIDATION-03.md) 继续排查。另建 04 候选，原 01、02、03 各 20 项清单均通过，原 TurnipMetal 02 独立回读通过。未联网，未接入平板，未写入真实启动分区。下文所有启动选择都由本地固件代码在主机上回放，未启动平板系统。

## 反复深睡唤醒

[新回放](test_repeated.inc) 将同一个寄存器模型跨多轮保留，并编译实际构建的 coldSleep、coldWake 与 sleepScanoutPostResume 函数。两种 AHB 时钟源各连续完成 128 轮电源域掉电重建，每轮改变两个中断使能值，再重复投递唤醒。模型里仍用模拟时钟、供电投票和内存页。扩展后的冷恢复检查在 03 上有 14/1008 项失败，04 为 0/1008。14 是失败断言数，包含两种时钟配置的重复覆盖。

- **2 项中断恢复失败**。电源域确实掉电、关闭确认超时时，03 撤销断电并重建控制器，但遗漏中断使能恢复。04 在确认双路扫描恢复后按本次快照恢复中断，重复唤醒不会再写。若有一路冻结，继续暂停画面提交。撤销不会增加成功冷启动次数，原有故障锁定保留。
- **12 项无效快照**。双路 DSI 主机、双路 PHY、电源域和 PLL 六处分别注入全 1。03 会把部分置位当成正常运行。04 拒绝该快照，避免拿它重建面板。
- 原有 532 项双路故障回放、128 组重复平台回调、4000 个刷新相位、80 组时钟或接口读数异常、32 轮触控恢复及 200 次接坞显示睡眠均通过。arm64e 显示对象最大静态栈 1424 字节。实际深睡驻留、首帧和触控时延、待机耗电仍需测量。

## 充电器插拔

[插拔用例](../y700_charge/test_hotplug.inc) 覆盖 8 次热状态拔插、16 次双口读数交替、同口快速重插、OTG、应答迟到及新旧批次混合。

- 03 在热暂停后拔插可能丢掉温度回差。04 在 46 °C 触发暂停后，43 °C 重新接入仍请求暂停。降至 42 °C 后解除热暂停，若 40–60% 档仍需限充，继续保持至 40%。
- 03 在换口后可能把旧的 BATTMGR 解除请求用于新连接。04 [菜单](PowerStatus.h) 和[内核](../y700_charge/Worker.inc) 共同核对连接编号。确认、发送、应答及回读之间检测到插拔或角色变化时，旧授权失效。旧客户端的单字段解除请求会被拒绝。普通模式切换保持原接口。
- 无通知、同一接口且两次采样完全相同的短暂拔插，软件无法辨别。已被固件接收的命令无法撤回。没有测量物理电流、旁路负载和温升。

## OTA 中断与自动回退

[文件事务](../y700_ota/Transaction.swift) 复核只读预检时的主备状态、身份、暂存摘要和权限。登记会话期间若备份变化，停止替换。已有 PREV 与原主文件一致时复用它。目标就是 PREV 时要求显式回退，避免先轮换唯一的回退文件。status 只报告可能残留的暂存文件。旧 TurnipMetal 02 和 01 至 04 的共 17 个输入通过 277 项离线检查，原 TurnipMetal 02 仅作基础检查。

[进程中断演练](../y700_ota/tests/powercut.py) 用完整文件从 03 full 更新到 04 full，另用 03 safe 区分尚未轮换的备份。分别在 5 个位置用 _exit 终止写入进程，跳过 Swift 的清理逻辑。每轮新建独立 FAT32 镜像，重新只读挂载，逐份核对摘要和暂存文件，再用[固件读包与计数逻辑](../y700_esp/firmware.py) 回放 0 至 4 次未确认前史，共 25 个选择全部符合预期。

| 退出点 | 主文件 | PREV | 未确认两次后 |
| --- | --- | --- | --- |
| 首次更新刚暂存新包 | 03 full | 尚无 | 暂停自动引导 |
| 新旧包均已暂存 | 03 full | 03 safe | 尝试 03 safe |
| PREV 刚替换 | 03 full | 03 full | 尝试 03 full |
| 主包刚替换，尚未最终回读 | 04 full | 03 full | 尝试 03 full |
| 手动回退刚暂存旧包 | 04 full | 03 full | 尝试 03 full |

- [4 KiB 数据块损坏实验](../y700_ota/tests/sector_loss.py) 使用普通文件副本。主文件缺失或首块被清零时，当轮选择 PREV。将偏移 141471744 的内部非空数据块清零，文件大小不变，固件读包与内核解析仍接受主包。工具使用可信 SHA-256 时拒绝这两份受损副本。内部损坏未必触发即时回退，只有启动确实连续未确认时才会转到备用文件。
- [启动计数](../y700_esp/test_lease.inc) 分别测试交接、健康清零记录各 65 个断写位置与 32 位序号回绕。修复驱动允许两个槽放反或保留字节异常的问题。当前固件允许主包尝试两次、PREV 再尝试两次，均未确认时暂停。健康清零后下次继续优先主包。备用启动不会自动覆盖磁盘主文件。计数写入也可能失败，计数不能证明实际加载文件的完整摘要。
- [跨版本往返](../y700_ota/tests/fat_image.py) 另测 03 full → 04 full → 03 full、回退中断重试、空白或缺失主包、无效备份和重复回退。两套演练共 26 次挂载，其中 13 次只读，每次卸载后 fsck_msdos -n 均通过。首次运行中断用例时，主机生成的 AppleDouble 伴随文件被测试程序误识别。修正后同时检查文件名、对应文件及头部标志，重新完整跑通。
- **断电边界**。终止进程后主机仍执行卸载和缓存同步。虚拟 FAT32 使用 512 字节扇区、4 KiB 簇。没有模拟任意 FAT 表项撕裂、真实 4 KiB UFS 写缓存丢失、物理断电或设备固件挂载。首次部署、主备同损或卷损坏仍需保留外部救援路径。未改动 UniXNU 引导器。

## 构建结果

四档独立回读通过，使用共同的 KC、Project、Data 种子和信任缓存，逻辑容量 464630317056 字节。每档核对 138 个模块、30 个驱动、48 条版本依赖、Project 内 133 个文件与 23 个 Mach-O 身份、权限及签名。使用[隔离主机依赖](host/README.md)。原有背光和显示源代码整型转换警告仍存在。

| 配置 | BOOT.BIN 字节 | SHA-256 |
| --- | ---: | --- |
| safe | 168589100 | `ead6e9214615151a2736865cc06b2047ec430f44cda402f0bced9f19ec6b427d` |
| charge | 168589100 | `45fec93595844779dbe1df4993db4d4fd4034c6c548b357cf7d1a53ea521008e` |
| panel | 168589100 | `bf04e6cf84cad6cfe7be60122625138d8ee41ce9f5238a74c2420e07c78d0792` |
| full | 168589128 | `91c269ce3b08413efbfc063e093547a5d94d9e00bfa57dbe07ab2ee370722512` |

- KC `2e167f7f15efba24d2d85a0897ead5a964f70c3cc35a57a7e80da400a2aa300a`
- safe/EFI/DARWIN/erhai-sensors.pack `148e34ba1f05402b2ca592729e601a0461f9f20db86d127e71af19b07fd2c717`
- tools/y700-ota `7a023f836e298fd1ef3caf0a1bc30c1e0d78e4bbc3e0af8a4dda74689b311ccc`
- SHA256SUMS `d537b72a3fe386c5fa8a98c97fe79605f1020715d0908e67f1d3c83d23424bbb`

## 复验

从本仓库根目录运行，构建另见[说明](README.md)。最后两条命令只挂载新建的临时镜像。不要将设备路径作为输入。

~~~sh
P=../turnip-build/TB322FC-TM02-PowerKit-04
Q=../turnip-build/TB322FC-TM02-PowerKit-03
A="$Q/full/EFI/DARWIN/BOOT.BIN"
B="$P/full/EFI/DARWIN/BOOT.BIN"
(cd "$P" && shasum -a 256 -c SHA256SUMS)
python3 -B y700_turnipmetal/lab.py --powerkit full --host-only
python3 -B y700_turnipmetal/lab.py --powerkit all --verify "$P"
bash y700_ota/test.sh ../turnip-build/TB322FC-TurnipMetal-02/EFI/DARWIN/BOOT.BIN ../turnip-build/TB322FC-TM02-PowerKit-{01,02,03,04}/{safe,charge,panel,full}/EFI/DARWIN/BOOT.BIN
python3 -B y700_ota/tests/sector_loss.py "$A" "$B" "$P/tools/y700-ota"
python3 -B y700_ota/tests/powercut.py "$A" "$B" "$Q/safe/EFI/DARWIN/BOOT.BIN"
python3 -B y700_ota/tests/fat_image.py "$A" "$B"
~~~

[验收记录](../../turnip-build/TB322FC-TM02-PowerKit-04-checks) 的 baseline.log 和 scanout.log 对应显示修复前后。baseline-03.patch 仅用于将 cold.prepare 在临时目录生成的三个文件还原到本轮开始时的 03 版本。项目代码与固件均无需打该补丁。cut.log 记录 5 个退出点及各次选择，sector.log 记录 4 KiB 故障，cross.log 记录跨版本回退。主机测试记录见 host.log、ota.log 和 independent.log。source.sha256 可从仓库根目录校验本轮涉及的源文件。
