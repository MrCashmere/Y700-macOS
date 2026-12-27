<!-- SPDX-License-Identifier: LicenseRef-MITNC-1.0 -->
# TB322FC · TurnipMetal 与 PowerKit 05

**v0.17.0 和 v0.17.1 只支持离线核验。** 本页的更新和回退步骤仅适用于原先已支持的版本。新工具不会据此开放这两个版本的设备写入。[版本限制](../y700_ota/README.md)

TurnipMetal 03 的四档候选保留 05 的策略，新增显示带宽管理和内屏抓取。请配套使用同一输出目录的 `tools/y700-ota`，旧工具会拒绝新增的 `native-gop-display-shot=1` 参数。仅在目标机需要截图时运行 `sudo tools/gop-shot --stdout > panel.png`，请保护好生成的文件。工具通过 Metal 解压原始帧，抓取时切帧会返回忙，静止画面后重试。

目标为国行 Y700 四代 16+512 GB、本地 v4 布局、macOS 27.3。四组本地候选使用相同的内核、Project、传感器包和空 Data 种子，只改变设备树中的启动参数。**尚无平板实测。** 先核对硬件、系统逻辑容量、启动器与同机恢复材料。旧内核没有 ESP 接口，首次部署仍依赖现有维护路径。保留原有启动包、传感器包、同机 ESP 与 9008 救援条件。

本版修复显示时钟反馈失效或双路视频配置未生效时误报唤醒、双口功率交替时保护延迟、刷盘或卸载期间失去权限仍报更新成功等问题。请使用本版随附的更新工具。

## 选包

| 目录 | 睡眠状态 | 面板冷恢复与触摸 DMA | 主机充电写入 | 验证重点 |
| --- | --- | --- | --- | --- |
| safe | 2 | 关闭 | 关闭 | 首次启动、菜单只读、温度、供电、接坞和 ESP 识别 |
| charge | 2 | 关闭 | 有条件启用 | 限充、回读、切回标准、断电重连 |
| panel | 2 | 开启 | 关闭 | 面板断电重建、触控重载、背光及刷新率 |
| full | 3 | 开启 | 有条件启用 | 离坞深睡、反复唤醒、外设与充电状态恢复 |

每个目录包含 EFI/DARWIN/BOOT.BIN、erhai-sensors.pack、boot-args.txt 和 SHA256SUMS。四组都默认关闭 ESP 写入租约。整套目录另附 tools/y700-ota、许可和说明。独立 CLI 需要管理员权限。整套目录下运行以下只读检查，使用可信构建记录中的摘要核对文件。校验清单本身不认证发布者。

~~~sh
shasum -a 256 -c SHA256SUMS
tools/y700-ota verify safe/EFI/DARWIN/BOOT.BIN --expected-sha256 "$TRUSTED_SHA256"
~~~

## 大缩放下的状态面板

v0.17.0 的 PowerKit 菜单按状态按钮所在屏幕的可见区域限制高度。顶部标题和按钮保持在原位，仪表盘与自定页的正文可滚动。切换页面后从顶部开始。手电只显示驱动已经发布且亮灭与电流一致的读数。缺少必要数据时不根据猜测切换。

`python3 -B y700_peripherals/test_controls.py` 在无窗口的 AppKit 控制器上回放 60 种模拟屏幕位置和高度，并用内存服务测试手电读数。实际弹窗位置、触摸滚动、背光与手电效果仍需实机核对。未接入供体的在线更新或重启入口。

## 查看 USB-C 数据口

新构建的 TM03 PowerKit 在管理菜单的“USB、充电保护与温度”中显示最近确认的数据口和原因。可右键点按状态栏图标、按住 Control 点按，或选择“更多选项”。每次打开管理菜单时更新一次，四档均可查看。

C1 是长边，C2 是短边 USB 2.0。数据口可能与供电口不同。复核中、选口失败、超过 15 秒的旧样本和未知状态都不显示端口号。主机角色和 xHCI 借用单独显示，角色消失后控制器可能仍在归还途中。显示的是最近上报的状态，不能据此判断枚举是否成功或实际链路速率。菜单不提供选口操作。

## 睡眠与恢复

离坞时短按电源键请求睡眠，再按唤醒。DP 或 USB 主机仍占用控制器时，短按只让显示器休眠。保留登录和锁屏设置。full 使用电源键唤醒掩码 1、轮询参数 250、GPU 挂起和 UFS 挂起。屏幕或存储未安全停机时可请求取消深睡。状态 3 是请求值，实际驻留深度、耗电和亮屏时间需要测量。

CSOT PP8807HB1-1 的 1904×3040 双路显示沿用本地刷新率和 AW99706A 背光路径。按 Y700 的 GPIO 72、73、98 和 37 条面板指令重建。初始指令失败时重置链路，最多三次。触控采用已有的 Y700 DMA 候选、GPIO 回退和固件重载。

先在 panel 下测试不同亮度、刷新率和方向，检查触摸、手写笔、音频、Wi-Fi、TF 卡及两侧 USB。再用 full 验证离坞短按、连续睡醒和长时间待机。分别记录按键至首帧、首个有效触摸及系统唤醒时间。出现黑屏、触控失效、存储错误或异常发热时停止测试，退回已验证的版本。以下查询均只读。

~~~sh
ioreg -r -c Sm8750Dpu -l -w 0 | grep -E 'Y700Cold|Y700SleepState|Y700ScanoutBlocked'
ioreg -r -c ErhaiPower -l -w 0 | grep -E 'Elden|FirmwareCharge|FirmwareProtection|Y700InputPort'
ioreg -r -c Sm8750Thermal -l -w 0 | grep -E 'hottest-cpu|gpu-temp|skin-mC'
ioreg -r -c EldenEspDisk -l -w 0
~~~

Y700ColdPanelReady 表示最近一次初始化或唤醒后的冷恢复可用状态。Y700ColdRebuilds 只计入双路扫描确认成功的冷恢复。Y700ColdCancelled 统计取消请求，Y700ColdCancelRefused 记录未获准的次数。Y700ColdFailed 或唤醒后 Y700ScanoutBlocked 为真时检查日志并停止循环。恢复中会回读两路视频控制、时序和中断使能。驱动会分别检查两路使能、运行状态和睡前已开启的帧计数器。停屏异常时先核实能否恢复扫描。寄存器访问失效、显示供电、撤销或扫描恢复失败时，驱动会保持画面提交和刷新率切换暂停。只看到屏幕亮起不足以证明已进入目标低功耗状态。

## 充电保护与温度

从 ErhaiStatus 菜单栏的管理菜单打开“充电保护与温度”。当前控制台用户可直接切换，驱动逐次核对身份和电池数据。菜单重新打开时读取硬件状态，显示 CPU、GPU、电池和机身温度，缺失值显示为“—”。芯片降频策略沿用本地版本。启用控制的配置额外提供电池 45 °C 暂停、42 °C 恢复的保护。电量不高于 10% 时交回固件管理。

- 标准模式释放本驱动的限充请求。80% 档在 80% 暂停、76% 恢复。40–60% 档在 60% 暂停、40% 恢复，不主动放电。
- 旁路会在外接供电时请求暂停充电。电池仍可能参与供电。还需实测电流、温升与负载，不能等同于物理断开。
- 只有确认原始 FCC 为 13,000,000 µA、数据完整且固件兼容时才开放切档。该值为固件上限，实际电流由固件控制。无有效读数时维持只读。断链时可能无法确认恢复，关机前先选标准并核对回读。EldenChargeWritePending 表示正在等待控制器或回读，EldenChargeReadbackMismatch 表示尚未确认目标上限。命令应答不会单独触发成功提示。
- 两口持续供电且轮流成为主要输入时，切换首批数据作废，随后用完整样本处理高温暂停和低电量接管。待输入稳定后再切档或解除限充。EldenFirmwareProbeComplete 表示当前连接的六项固件探针都有效。电池读数正常时，固件保护状态仍可能未知。
- 联想普通窗口、欧盟窗口和手动禁充仅识别。仅对标准 BATTMGR 限充提供单独确认的解除操作，需满足供电、温度和六项探针条件。确认框显示本次要解除的限充区间。服务、连接或区间变化时旧确认失效。拔插、切换接口或唤醒后重新打开菜单核对。菜单与驱动须配套，旧版单字段解除请求不再受理。EldenChargeInputPort 的 1 和 2 分别对应长边和短边，0 表示尚未确认输入。EldenChargeInputGeneration 标记本次连接。操作可能持续到重启后。选择标准不会触发解除。只有回读确认关闭才显示成功。

## 机内更新与回退

启动兼容版本后用 tools/y700-ota status 检查。更新细节见随包 tools/README.md。使用本版工具从 PowerKit 02 升级时，旧内核只申请一次 180 秒写权限，余量不足 30 秒时中止。PowerKit 03 至 05 内核将首次申请与续期分开，权限过期或休眠撤销后应重新核对文件。05 在 UFS 读写或同步报错时也会收回写权限。工具在刷盘和卸载后复查权限，报错时文件可能已经切换，需重新核对主备摘要。只替换同机 ESP 的 BOOT.BIN。工具先核对容量、身份、可用空间、启动计数和摘要，再临时申请写入权限，写临时文件、同步、回读、保留 BOOT.PREV.BIN，最后通过同目录改名切换。若备用文件已与旧主文件完全相同，工具复用该备份。若申请写入的内容就是已有备份，应先核对摘要并使用 rollback。中断后先在 status 查看主备摘要、空间和暂存文件，保留同机恢复材料。成功后仍应核对文件，手动重启。本次启动一旦开始替换文件，即使先执行了回退，也不可再次轮换备份。仅在只读检查或暂存阶段失败时才可排障后重新尝试。

主包缺失或装载阶段解析失败时，匹配的 UniXNU 可在同一轮尝试 PREV。连续两次主包启动未确认后，下一轮会尝试从 PREV 启动。进入登录窗口或桌面即可清零计数，后续故障需使用 rollback 显式恢复。备用启动不会永久改写主文件。单文件替换不保证 FAT32 任意断电后都可恢复。该机制不更新 Android、macOS 系统数据、引导器或传感器文件。首次部署还没有经过验证的 PREV 时，不能依靠自动回退。

## 源码构建

使用历史 I 输入时，先按[相机重编步骤](../README.md#4-构建-turnipmetal-03-候选文件)在独立工作目录准备当前对象，保留原 I 目录。使用本次重建的 I 时，请按[重建 I 的独立终端](../y700_build/README.md#重建-i-的独立终端)提供环境及 `--rebuilt-i`。

在本地复现仓库根目录使用 TurnipMetal 02 已固定的 I 版输入、上游 0.15、Apple SDK 和 ../chenyuhao0628-legion-y700 的 elden 板级文件及补丁 02、03。所有板级改动应用到临时副本，默认构建及原有 --ports 模式保持独立。若在不允许读取 CTR_EL0 的虚拟机中运行，改用 y700_powerkit/host 下的可选主机依赖构建说明。

~~~sh
export PATH="$PWD/../bin:$PATH"
export PYTHONPATH="$PWD/../peripheral-build/i/host-deps"
export Y700_UNICORN_PYTHON=/usr/bin/python3
python3 -B y700_turnipmetal/lab.py --tm03 --powerkit full --host-only
python3 -B y700_turnipmetal/lab.py --tm03 --powerkit all --boot ../turnip-build/TB322FC-TM03-PowerKit-05
python3 -B y700_turnipmetal/lab.py --tm03 --powerkit all --verify ../turnip-build/TB322FC-TM03-PowerKit-05
~~~

构建输出须为新目录。复现 02 图形路径时去掉 `--tm03`，另选输出目录。旧包的工具逐字节验证需使用构建时的提交与工具链。面板时序与重试来自 [Legion elden 补丁 02](https://github.com/chenyuhao0628/legion-y700-gen4-macos/tree/0c58a093b16317806a316ee00e1ce1d38c12a14b)，充电与 OTA 参考 [63bb0b66](https://github.com/chenyuhao0628/legion-y700-gen4-macos/tree/63bb0b66a2f1f1f79bfaabeb2343041295171468)。上游版权归 chenyuhao0628、yzddMr6 及贡献者，保留 BSD-2-Clause-Patent 和逐文件许可。仅供本机测试，不包含公开分发授权。
