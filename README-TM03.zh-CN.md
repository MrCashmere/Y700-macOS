# macOS on Lenovo Legion Y700 Gen 4

> 历史 TM03/1.0.1 记录快照：当前主线源码和工具 1.2.0 见 [README](README.md)。以下保留当时输入、状态和实机证据。

## 1.1.0 实验分支（仅源码）

本分支提供 [FC 1.1.0 源码适配、复验命令与已知缺口](y700_turnipmetal/v110/README.md)及[逐功能迁移矩阵](y700_turnipmetal/v110/AUDIT.md)。运行 `python3 -B y700_turnipmetal/lab.py --tm110` 查看显式入口。下方 **1.0.1 仍是历史默认源码入口**；`UniToolKit candidate-status --version 1.1.0` 只读查询实验状态，不改变 0.17.1/TM03 的历史包匹配。

**[FC ADSP/RPMh：R211–310 离线报告](y700_turnipmetal/v110/AUDIT_310.zh-CN.md)**：1.1 显式源码入口已按 owner 分开申请/撤回两条电源票，保留失败的撤销以供重试。新增 100 轮及历史 210 轮均在同一源码提交复验；不是对开机、Wi-Fi 或 GPU 实机恢复的确认。

已在实际生成的内外屏、DP AUX、Type-C 角色、蓝牙、音频、Wi-Fi 计数/扫描生命周期、UFS 完成队列、方向键、拒绝刷新事务及图形编译器上做离线对照。FC8 用户态路径保留，新 10-bit 条件配对与异步队列为独立宿主实验，必须单独拒绝尚未验证的目标能力。**没有可安装的 1.1.0，也没有证明 TB322FC/FU 可启动、能快充或已支持 10-bit / HDR。** 没有新 Release、OTA 或设备验证。

联想拯救者 Y700 第四代（elden / Snapdragon 8 Elite）的实验性 macOS 移植，目标机型为国行 TB322FC。项目[源码版本为 1.0.1](VERSION)，默认源码图形栈为 [TM100（1.0.1）](y700_turnipmetal/v100/README.md)，[已有系统候选匹配版本 I 系列 v0.17.1](CANDIDATE_VERSION) 与 [TurnipMetal 03](y700_turnipmetal/README.md#turnipmetal-03) 保留。[UniToolKit v0.17.2](UniToolKit/README.md) 提供 Windows、macOS 和 Linux 本地采集与打包工具。

## 1.0.1 源码更新

本分支面向国行 TB322FC 16+512。默认源码入口使用 TM100，系统和 TurnipMetal 分别固定到 `c19de4b5`、`20f51840`。历史镜像仍匹配 0.17.1 / TM03 / 26C62。1.0.1 尚未生成或验证可刷系统包。

- **图形与内屏**　更新纹理缓冲区、顶点属性和着色器编译，加入内存压力回收。内屏停扫失败时保留旧帧，亮屏后重放最新画面。
- **无线与电量**　蓝牙等待命令回复时可休眠，保留接收尾帧。无线源码配对 26C91，并更新 AirLink 发包池、局域网发现和 Wi-Fi 重连。低电量判断在唤醒后重新计时。
- **前摄和更新**　GC08A8 发生迟到帧时保留原目标，持续超时后隔离 DMA 并尝试关闭传感器。机内更新增加根卷与容量核对。

[逐项移植和复验](y700_turnipmetal/v100/INTEGRATION_101.md) · [默认 Linux 主机 CI](y700_turnipmetal/v110/ci/README.md) · [Darwin 全量验证](y700_ci/README.md) · [机内更新保护](y700_ota/README.md) · [候选版本检查](UniToolKit/README.md)

运行 `python3 -B y700_turnipmetal/lab.py` 查看源码入口。传入固定检出路径后才生成源码或运行测试。显式 `--tm100` 仍有效，历史 `--tm03`、`--host-only` 和镜像回读命令保留。运行 `PYTHONPATH=UniToolKit python3 -B -m unitoolkit candidate-status` 可查看各版本的用途。

## 1.0.0 历史源码验证

| 轮次 | 具体变化 | 离线证据及边界 |
| --- | --- | --- |
| 1 · [Metal4 绑定与 FC 来源核验](y700_turnipmetal/v100/AUDIT_20261228.md) | 绑定按每张参数表声明的资源槽数处理；整树清单与 UFS 五槽投票加入独立对照。 | 53 项绑定回放旧 15 项不符、新 0 项；9 个 GPU 和 31 个外设叶对象核实平台，不等于整套驱动已链接。 |
| 2 · [完整源码到对象的对应关系](y700_turnipmetal/v100/FC_CHAIN.md) | 显示和公共源树一起封存；实际资源视图描述符原地自复制保留原值。 | 当轮 1,686 个普通文件；21 项反例拒绝错误的对象或链接输入。51 单元的该组收据是合成回放，不是真实目标构建。 |
| 3 · [内屏 Night Shift](y700_turnipmetal/v100/PANEL_COLOR.md) | 先把白点转换到编码域，再分别应用左右半屏原有校准。 | 721,379 个判断：旧 458,490 个不符、新 0 个；未做色度仪测量。 |
| 4 · [AVC/HEVC 原生竖幅](y700_turnipmetal/v100/PORTRAIT_ENCODING.md) | 让 1904×3040 录屏帧通过已有 DCI 4K 范围，保留 256 MiB 限额。 | 216 项判断旧 48 个不符、新 0 个；12 组 Y/UV 平面按字节比较，未测硬件录屏。 |
| 5 · [外屏切档恢复](y700_turnipmetal/v100/DP_MODE_RESTORE.md) | 同一显示器新档失败先还原上个已确认档；同一编号对应新的时序时允许重新选择。 | 真实生成的 FC worker/GOP 在两种编译配置下共 100 个判断，旧 16 个不符、新 0 个；显示五组通过。没接物理显示器，不能据此宣称外屏已无黑屏。 |

早期记录见[原功能清单](y700_turnipmetal/v100/FEATURES.md)与[第五轮命令](y700_turnipmetal/v100/DP_MODE_RESTORE.md#如何复现)。复核这些旧报告需明确指定 1.0.0 并使用当时的源码。当前版本新增独立的熄屏唤醒组。

## v0.17.1 内屏启动修复

部分 TB322FC 在首次启动时会从 120 Hz 切换到 165 Hz。v0.17.0 在两路计数使能寄存器都读到零时拒绝切换，导致 WindowServer 退出。v0.17.1 会先确认两路帧计数和扫描行都在推进，再按原流程校验带宽、锁存和时序。默认保留 60、90、120、165 Hz。

**使用修复需要从本版源码重建 TM03。** [UniToolKit](UniToolKit/README.md) 的 ZIP 仅提供采集、检查与打包工具。重新打包旧 BOOT.BIN 无法更新驱动。机内 OTA 对 v0.17.0 和 v0.17.1 仅支持离线核验。

## v0.17.1 的验证范围

历史 Y700 镜像/包匹配版本仍为 0.17.1；UniToolKit 工具独立编号为 0.17.2，默认只读源码查询为 1.0.1，而非提升包匹配版本。系统仍按 macOS 27.3（26C62）准备，TM03 仍从固定的 v0.15.0 源码及经核验的对象开始构建。

| 路径 | 变更与证据 |
| --- | --- |
| FC 与 TM03 | 独立外屏页表与故障定位、双屏 GPU 等待、开放 GOP 同会话恢复、普通电池通知节流、UFS 回调栈、DP 音频和相机同步。保留双 VIG QSEED4、双 USB-C、2K240 DSC、停流确认及原厂保护。主机模型和离线试链接见[构建记录](y700_build/README.md)。 |
| 无线 | Wi-Fi DTIM 和蓝牙 HCI 改动已在驱动源码上回放。现有 I 版无线预编译对象仍沿用原输入，两者须分别验收。 |
| 图形 | [Metal 配对候选](y700_turnipmetal/metal_candidate/README.md)独立重编译编译器、Mesa 和驱动，验证纹理、颜色、模板、计算和重心坐标。[GPU 多环调度](y700_turnipmetal/scheduler/README.md)仅有独立主机模型。两者均未替换默认图形组件。 |
| 工具 | [UniToolKit](UniToolKit/README.md) 仅发布工具源码、测试、文档和许可。校验涵盖文件内容、版本、两份参考实现和重打包一致性。v0.17.1 的 [OTA](y700_ota/README.md) 仅支持离线核验。 |

在一台 TB322FC 上，基于 v0.17.0 并带有相同显示补丁的本地构建完成 120 → 165 Hz 切换，进入桌面并通过 360 秒启动保护检查。v0.17.1 标签构建尚未单独上机。触控、Night Shift 观感、外接显示、蓝牙、Wi-Fi、休眠和功耗仍待实测。未发布系统镜像或刷机包。

## v0.15.0 历史更新

- **内屏显示**　[双 VIG 硬件缩放](y700_turnipmetal/PANEL-SCALE.md)让 1524 × 2432 等合格全屏画面由两路 QSEED4 同步放大到 1904 × 3040，减少较大文字模式下直接改写扫描缓冲造成的撕裂。修复还覆盖高刷切档、光标同址重绘、延迟锁存和深睡唤醒。默认提供 60、90、120、165 Hz，[144 Hz](y700_turnipmetal/PANEL-144.md) 仍为独立候选。
- **外屏和双 USB-C**　DP 等待翻帧或停流确认后再归还映射与控制器。接坞保护覆盖系统自动休眠。[PowerKit 05](y700_powerkit/README.md) 可显示已确认的数据口、选口原因及控制器占用。
- **视频和外设**　增加视频初始化失败时的资源清理、Metal 纹理用途查询修正、传感器配置列表兼容和温控调频约束。校准相机的横屏方向更新在单独的 `--ports` 路径中验证。

**历史证据**　合入的 [A16 源码 ba5f15c](https://github.com/MrCashmere/Y700-macOS/commit/ba5f15c9a4464a37f34da520d1ac26623f101947) 已通过 121 项公开检查、独立 `check.sh`、两次 arm64e 试链接以及 5 份历史镜像和 7 份候选的离线回读。该记录在系统版本切换前产生。v0.15.0 的实际启动、画面撕裂、外屏热插拔、休眠与功耗仍待真机验证。

**TM03 离线基线** [5ba37e3](https://github.com/MrCashmere/Y700-macOS/commit/5ba37e3d12d7f3119c71f4730e8dea6fef308fc7) · [验收记录](y700_turnipmetal/RECOVERY-03.md#第六轮复验) · [公开源码测试](y700_ci/README.md)

**从哪里开始**　有原版 v4 Darwin 文件和匹配的 TB322FC 厂包时，请按[重建指南](y700_build/README.md)准备独立工作目录。已有本机候选目录时，可用 [UniToolKit](UniToolKit/README.md#3-自动打包) 生成 OTA 或首装材料。工具 ZIP 只含源码、测试、文档和许可，未附系统、固件或设备校准。原厂整机首装尚未验证。

**[TurnipMetal 02 实机记录](y700_turnipmetal/README.md#首次实机启动)** 来自一台 TB322FC（16 GB / 512 GB）。机主确认桌面和触摸正常，内屏记录到 1904 × 3040 UBWC 压缩帧。QHD / 4K 外屏仍默认复制，直扫需单独开启。

[本机打包教程](#本机打包教程) · [官方解锁](#y700-gen4-官方解锁) · [构建指南](y700_peripherals/README.md#构建和检查) · [外设验收](y700_peripherals/PACKAGE.md#外设验收) · [显示验收](y700_peripherals/PACKAGE.md#显示与待机验收) · [原厂校准](#原厂校准数据对照表) · [Update History](UPDATE_HISTORY.md) · [致谢与许可](#致谢与许可)

**I 版新增外设仍待实机验证。** 此版加入有线妙控板、蓝牙妙控键盘、USB 连接的 iPhone / iPad、CDC ACM 串口和 USB 数字音频支持。已引入上游等时传输修复，针对 USB 声卡播放约一秒就停止的问题。实机验收须分别检查音频持续播放、录音及拔插恢复。[移植与测试](y700_peripherals/README.md#usb-外设)

此前 H 版已在一台 TB322FC 上正常进入桌面。长边 USB-C 的 2K240（DSC 8 bpp）、DP 音频与 USB 3.2 Gen 2 共存已集成，**三项同时运行和双口切换仍待实机验证**。

> **接入扩展坞后，触摸和键鼠可能停顿约两分钟。** 恢复时积压的操作可能一起执行。请先保存工作，停顿期间避免反复点击或输入命令。

## H 版实机验证

本次测试使用 [3f359fa](https://github.com/MrCashmere/Y700-macOS/commit/3f359fa16c2b7eb0ffe97ef742739fb05185d8b7) 构建的 H 版。系统保留基线 NativeAdrenoMetal 和 Turnip，未打包实验版 Native Metal。以下时间从内核启动算起。

| 检查项 | 本次结果 |
| --- | --- |
| 启动卷 | 1 GiB 全卷回读与预期镜像逐字节一致，启动日志确认 H v0.14.8 |
| 图形会话 | 第 42 秒启动 WindowServer，第 56 秒检测到 loginwindow |
| 桌面 | 第 86 秒和第 101 秒均检测到 Finder、Dock、SystemUIServer 在运行，机主确认桌面显示正常 |
| 稳定性 | 采样至第 175 秒，未见内核或桌面进程崩溃、GPU 页故障、卡死或恢复记录。仍需长时间运行和应用渲染测试 |

本次结果只覆盖这台设备。TB322FU 及其他内存容量、分区布局的兼容性需分别确认。

## DP 输出、音频与 USB 共存

长边 USB-C 先尝试普通 RGB 输出，优先 1080p60。可选档位取决于显示器声明的时序、链路训练结果和可用硬件。可在「系统设置 → 显示器」切换档位，对照「更多 → DP 镜像触控」和显示器信息页检查实际信号。

| 路径 | H、I 版实现 | 仍需实测 |
| --- | --- | --- |
| [四通道直连](y700_dp/README.md#支持范围与离线核验) | C/E 使用未压缩 RGB，按链路能力提供 1080p、1440p 及 4K 档位 | 复测 1080p60 和 2560×1440 240 Hz。4K60 尚未实测。另需检查正反插、热插拔、切档失败回退及唤醒重连 |
| [两通道 DSC](y700_usb3/coexist/qhd240/dsc8/README.md) | D/F 协商到 HBR3 ×2，显示器提供指定 2560×1440 240 Hz 时序、DSC 1.2、FEC 和立体声，且 DCE2 可用时，才追加 DSC 8 bpp 档位 | 确认显示器实际收到 240 Hz 信号，同时播放音频并持续读写 USB 设备 |
| [DP 音频](y700_headset/DisplayAudio.inc) | DisplayPort Audio 提供 48 kHz 双声道 LPCM，切档时暂停播放 | 检查左右声道、音画同步、切档续播和拔插后的音频路由 |
| [USB 3.2 Gen 2 与双口切换](y700_peripherals/README.md#长边共存与图形基线) | 两口共用数据控制器。长边取得控制权后尝试 SuperSpeed，短边电脑的数据连接会暂停 | 核对 xHCI 是否协商到 10 Gbit/s（日志 `Y700 D/F USB: Gen 2`），另测读写吞吐量。按两种插入顺序测试，确认拔坞后短边恢复 |

240 Hz 指外屏信号刷新率，应用帧率需另测。历史 H、I 线性回退路径使用单缓冲，画面可能撕裂。TM03 的 QHD/UHD 压缩输出使用[双窗口](y700_turnipmetal/README.md#dp-外屏)，仍需实测。4K 的 RGB565 帧缓冲可能产生色带。当前未开放 1440p 260 Hz。

## 已知问题与临时处理

- **[接坞后输入停顿](y700_peripherals/README.md#排查接坞后输入停顿)** 尚未解决，即使系统已识别 USB 设备，触摸和键鼠也可能暂时无响应。拔坞前请先在系统中弹出外接存储。
- **[镜像触控方向异常](y700_peripherals/README.md#镜像源与直触)** 仍需复测。默认勾选「更多 → DP 镜像触控 → 优先以内屏为镜像源」。若拖动方向颠倒，可手动将内屏设为镜像源。自动切源可能短暂闪屏，扩展桌面不触发切源。
- **[屏幕键盘落点偏移](y700_peripherals/PACKAGE.md#镜像触摸与键盘验收)** 需复测横屏、倒置竖屏、锁屏和不同缩放。指针转换仅适用于 270° 单内屏、1520×952 逻辑点的系统屏幕键盘。手写笔靠近、开启切换控制或存在独立 LockKeyboard 启动配置时，转换会暂停。键盘外误触时，可在「更多」取消勾选「屏幕键盘指针转换」。
- **光标残影**　本版已调整光标队列和同址刷新。左上角残留箭头是否消失仍需实测。「更多 → 触控与光标状态…」可查看镜像源和起按计数，不记录落点、按键或画面。

## 其他功能与待验证项

| 功能 | 当前实现 | 待验证项与限制 |
| --- | --- | --- |
| [内屏](y700_display/)与[刷新率](y700_refresh/) | 1904×3040 面板，60 / 90 / 120 / 165 Hz，默认 120 Hz | 各档切换、触控、背光和持续渲染表现待复测 |
| [调度](y700_perf/daemon.cpp)与[休眠](y700_peripherals/README.md#待机与调度) | 亮屏节能、GPU 和 UFS 挂起、s2idle，保留电源键唤醒 | 调度服务接管、存储读写与恢复、同亮度同刷新率下的功耗待测 |
| [充电与菜单栏](y700_status/README.md) | 固件管理充电与 OTG。带 `+` 的读数表示电池净充功率，缺少可信读数时显示 `--` | 双口净功率待测。系统端无法设置充电上限或暂停输入 |
| [传感器与旋转](y700_builtin/service.py)、[磁吸合盖](y700_peripherals/Hall.h) | 启动时已加载 498 项传感器配置，收到霍尔事件 `near=0` | 四向旋转、方向锁、合盖息屏和开盖唤醒待验。深睡时保留电源键唤醒路径 |
| [前后摄像头](y700_camera/README.md) | 相机服务已就绪。后置 S5KJNS、前置 GC08A8，一次使用一路 | 实际取帧、方向、色彩、帧率、后摄对焦和休眠恢复待验 |
| [内置音频](y700_av/)与 [USB-C 模拟耳机](y700_headset/README.md) | 双扬声器、双麦克风，双口支持无 DAC 转接头及耳麦 | 短边器件型号、双麦录音质量、耳麦并发录放及拔出后恢复内置音频待验。未实现线控按键 |
| [TF 卡](y700_sdhc/sdhc.cpp) | 支持读写、弹出、热插拔和唤醒后重新识别 | 需用多张实体卡验证。先备份，拔卡前从系统弹出 |
| [双线性马达](y700_haptics/README.md)与[手电筒](y700_sdhc/torch_priv.cpp) | 左右马达可独立或同步触发，键盘反馈默认关闭。手电筒提供关、低、中、高四档 | 振动强度、同步性及持续照明时长待验 |
| [小组件](y700_sdhc/aks_unlock.cpp) | 处理空密码账户首次登录后的占位内容 | 已通过模拟测试，仍需逐项检查实际显示 |

## 从哪里开始

仓库仅提供源码和说明。构建前请备份目标设备，确认有可用的恢复路径，并[提取本机校准参数](#原厂校准数据对照表)。请勿使用其他机型的安装器、分区地址或刷机 XML，切勿将 `BOOT.BIN` 作为分区镜像写入。

- **构建 I 版**　先读[构建说明](BUILD.md)，再按[组合构建指南](y700_peripherals/README.md#构建和检查)生成本机专用包。
- **离线检查**　在 Linux 或 WSL 安装 Python 3.11+、Clang、GCC 和 G++，运行 `bash check.sh`。无需连接平板。
- **采集与打包**　[UniToolKit](UniToolKit/README.md) 从已连接设备获取传感器参数，并自动打包 OTA 与从0刷全量包；当前仅完成 macOS 主机回放。Windows、Linux 及实际采集仍需分别验证。
- **单独使用键盘**　[Y700 Keyboard](Y700Keyboard/README.md) 支持简体拼音和 ABC，可单独构建。
- **调试环境**　调试构建可开启 USB Shell 和 HID 输入。只连接可信电脑，勿在此类配置上处理敏感数据。

## 本机打包教程

### 单独打包 UniToolKit

在仓库根目录使用 Python 3.11 或更新版本，选择尚未使用的输出目录。以下命令不连接设备。

```sh
python3 -B UniToolKit/test_unitoolkit.py
PYTHONPATH=UniToolKit python3 -B -m unitoolkit release --out ../release-unitoolkit/0.17.2
(cd ../release-unitoolkit/0.17.2 && shasum -a 256 -c SHA256SUMS)
python3 -B y700_ci/test_toolkit_archive.py ../release-unitoolkit/0.17.2
```

输出包括 `UniToolKit-0.17.2.zip`、单独的 SHA-256 文件、校验清单和发布说明。解压后进入 `UniToolKit/`，运行 `python3 -B -m unitoolkit --version` 核对版本。

### 新工作目录构建 TurnipMetal 03

在 Apple Silicon Mac 上准备[本地输入和工具](y700_build/README.md#本地输入)，从空父目录运行。完整流程无需连接平板。Debian x64 可运行源码检查和首装数据检查。

```bash
set -euo pipefail
umask 077
git clone --single-branch --branch main https://github.com/MrCashmere/Y700-macOS.git latest
cd latest
python3 -B y700_build/test_build.py
python3 -B -u y700_build/pipeline.py fetch
python3 -B -u y700_build/pipeline.py import --source /path/to/local-inputs --offline
python3 -B -u y700_build/pipeline.py all --offline
python3 -B y700_build/full.py matrix
```

构建输出位于 `../turnip-build/TB322FC-TurnipMetal-03/`。从原厂 Android 首装还须检查独立引导、系统盘及实际分区表。容量表只显示空间预算，六种组合均待首装验证。详见[首装数据检查和归档](y700_build/README.md#原厂首装检查)及[给 Dots 的任务说明](y700_build/DOTS.md)。

### 历史 I 工作目录的文件更新流程

第 3 步检出旧提交以复现固定的 I v0.14.9 输入，完成后切回 `main`。已有原版 v4 和厂包的新构建请使用上面的入口。

| 已有输入 | 可以完成的工作 |
| --- | --- |
| 主仓库和两份固定上游源码 | 第 1 步的主机测试 |
| 匹配的 E 基线、工具链和本机备份 | 第 2、3 步生成 I v0.14.9 文件更新包，使用 NativeAdrenoMetal |
| 通过固定摘要检查的 I 输入、当前分支重编的相机对象及上游 v0.15.0 文件 | 第 4、5 步生成 TurnipMetal 03 候选文件和本地 ZIP，并在原构建环境回读 |

**下文两种历史 ZIP 都含本机数据，仅适用于文件更新。** 不要把 `BOOT.BIN` 当作分区镜像。按 [NOTICE](NOTICE) 将合并二进制、固件、校准文件和归档留在本地，不上传到 Git、Release 或公开日志。

### 1. 从 GitHub 拉取并检查源码

基础检查需 Git、Python 3.11+、Clang 和 C/C++ 工具链，Linux / WSL 可运行。在空工作目录中打开独立的 Bash 会话，按顺序执行。命令报错时该会话会退出，请先处理错误。

主仓库保留完整历史，E 复验会读取旧版 `dual.c`。[调度服务构建脚本](y700_perf/build.sh) 按 `latest/` 查找头文件，请保留这个目录名。已有检出时跳过克隆，进入主仓库根目录核对版本。

```bash
set -euo pipefail
umask 077
git clone --branch main --single-branch https://github.com/MrCashmere/Y700-macOS.git latest
git clone --branch v0.15.0 --depth 1 https://github.com/yzddmr6/onepluspad-2pro-macos.git turnip-upstream-015
cd latest
python3 -B -c 'import sys; sys.exit(0 if sys.version_info >= (3, 11) and __debug__ else "需要 Python 3.11+ 并开启断言")'
git rev-parse HEAD
git cat-file -e 91302eaf9eb7cca902a1af8ba29ef7fc96952405:y700_dual/dual.c
test "$(git -C ../turnip-upstream-015 rev-parse HEAD)" = c5dee36fa8637bc6b558168fc0609f5ae8750547
test -z "$(git -C ../turnip-upstream-015 status --porcelain)"
bash check.sh
```

另按[公开源码准备说明](y700_turnipmetal/README.md#仅用公开源码复验)准备锁定的 elden 板级源码。完整 [TurnipMetal 主机测试](y700_turnipmetal/README.md#仅用公开源码复验) 请在 Apple Silicon Mac 上使用命令行开发工具、patch 和支持 ASan / UBSan 的 Apple Clang。若 x86_64 主机报 ARM 指令错误或进程被系统终止，请保留失败日志，在上述 Mac 环境中复测。

```bash
python3 -B -u y700_turnipmetal/lab.py --tm03 --host-only
```

最后应看到 `PASS TurnipMetal host models, public sources only`。此时还没有生成镜像。

### 2. 准备本机工作目录

余下步骤从 `latest/` 执行。完整构建使用 Apple Silicon Mac、macOS 26.5 Kernel.framework 头文件、Apple 命令行开发工具、Python 3.11+、LLVM 18、7zz、`fdtget` 和 `fdtoverlay`。需要可用的 `codesign`、`hdiutil` 和 APFS 文件镜像挂载环境。详见[私有输入](y700_peripherals/README.md#私有输入)。

| 位置 | 内容 |
| --- | --- |
| `../bin/`、`../work/` | 复现 E 所用的编译器包装器、Python、7zz、LLVM 工具及完整工作树，含 `builder`、`native-kexts`、`persistent-kexts`、`driver-inputs` |
| `../project.img`、`../settings/candidate/E-dual-settings.BOOT.BIN` | 同一次 E 构建的 Project 卷和启动文件。后者可用 `Y700_E_BOOT` 指定绝对路径 |
| `../peripheral-build/private/E.sha256` | 来自已核验 E 基线的 SHA-256（64 个小写十六进制字符），文件内仅放摘要。也可设置 `Y700_E_SHA256` |
| `../integration/native-metal/g3-g5/` | [prepare.py](y700_perf/prepare.py) 校验的 `power-v2`、`soc-performance` 源文件，可改用 `Y700_G3_G5` |
| `../../stock/images/`、`../stock.acdb` | 匹配的 `vendor_boot.img`、`dtbo.img` 和 SKU2 音频数据 |
| `../device/vendor/`、`../device/persist.img` | 本文的示例路径。使用匹配的 vendor 目录和[本机原始 ext4 校准备份](#原厂校准数据对照表)，两者都放在仓库外 |

E 的工作树和原始文件没有随 Git 发布。`build.py` 会在副本中重新链接 E 并逐字节比较内核，缺少基线时无法跳过这一步。以下环境设置也适用于已有 I 工作目录的读者。

```bash
export PATH="$PWD/../bin:$PATH"
out="$(cd .. && pwd)/peripheral-build/i"
export Y700_BUILD_OUT="$out"
export PYTHONPATH="$out/host-deps"
export Y700_UNICORN_PYTHON=/usr/bin/python3
```

### 3. 生成 I 版 ZIP

已有匹配的完整 I 工作目录时直接去第 4 步。新建时使用独立的工作目录，保留已有的 I 和 `private/` 备份。替换示例中的两个设备输入路径。`inputs.py` 会在 `../peripheral-build/private/` 写入本机传感器包和马达波形。

下面的命令在全新检出中暂时切换到 I 版提交，使用提交日期生成版本记录，完成后回到 `main`。若在本地阅读 README，请先保留本页副本，切换提交时文档也会跟着切换。

<details>
<summary>展开 I v0.14.9 构建和打包命令</summary>

```bash
test -z "$(git status --porcelain)"
git switch --detach 5ec89c0fac51f32ab9265ff08a7682025e01b318
export SOURCE_DATE_EPOCH="$(git show -s --format=%ct HEAD)"
mkdir -p ../peripheral-build
mkdir "$out"
"$Y700_UNICORN_PYTHON" -m pip install --target "$PYTHONPATH" 'unicorn==2.1.4'
python3 -B y700_peripherals/inputs.py --vendor ../device/vendor --persist ../device/persist.img
ln -s ../private "$out/private"
python3 -B y700_usb3/stock_phy.py
bash y700_usb3/test.sh
bash y700_usb3/dp_audio/test.sh
bash y700_usb3/coexist/qhd240/dsc8/test.sh
bash y700_perf/build.sh
bash y700_idle/test.sh
python3 -B y700_refresh/test_f11.py --objects
python3 -B y700_refresh/test_cursor_probe.py
bash check.sh
python3 -B y700_dual/test_handoff.py
for check in loan ptn pan power_telemetry
do
    bash "y700_dual/test_${check}.sh"
done
for part in peripherals camera dp haptics headset
do
    bash "y700_$part/test.sh"
done
bash y700_camera/build.sh "$out/camera"
python3 -B y700_camera/audit.py "$out/camera"
python3 -B y700_peripherals/desktop.py "$out/apps"
python3 -B y700_peripherals/desktop.py "$out/apps-exp" --experimental
python3 -B y700_peripherals/project.py "$out/upstream" "$out/apps"
python3 -B y700_peripherals/project.py "$out/combined" "$out/apps-exp" "$out/camera/install"
python3 -B y700_peripherals/build.py upstream
python3 -B y700_peripherals/build.py combined
python3 -B y700_peripherals/bundle.py
unset SOURCE_DATE_EPOCH
git switch main
```

</details>

若 USB 等时传输测试报 `SIGILL`，可在本机终端检查 Unicorn 能否初始化。构建中断后用 `git status` 检查当前提交，解决错误并完成 I 版校验后再继续。不要在已有的 `camera/` 目录上重复构建。

[打包脚本](y700_peripherals/bundle.py) 会复验对照组和组合版，再将组合版封装为 `Y700-Gen4-I-v0.14.9.zip`。看到 `PASS archive` 后检查外层摘要、压缩数据和目录。应当只有 `README.md`、`SHA256SUMS`、`EFI/DARWIN/BOOT.BIN` 和 `EFI/DARWIN/erhai-sensors.pack`。

```bash
(
    cd "$out"
    pkg=Y700-Gen4-I-v0.14.9.zip
    shasum -a 256 -c "$pkg.sha256"
    unzip -t "$pkg"
    unzip -Z1 "$pkg"
)
```

### 4. 构建 TurnipMetal 03 候选文件

开始前请确认已经回到 `main`。历史 I 的 BOOT 和 Project 只作固定输入。新版组合内核还要使用当前提交编译的相机对象。[lab.py](y700_turnipmetal/lab.py#L406) 把 `camera/` 链接到临时目录，[外设构建](y700_peripherals/additions.py#L108) 直接取其中的 `camera/native-kexts`。第 3 步生成的旧对象会使[组合内核摘要检查](y700_turnipmetal/lab.py#L212)失败。

请先保留完整的原始工作目录。在**另一份独立工作目录**按第 2 步准备当前检出、工具链、`work/` 和本地输入。复用历史 I 的 `combined/`、`apps-exp/VERSION`、`host-deps/`、`perf/`、`private/` 及必要的链接目标。不要带入原来的 `camera/` 目录或同名链接。I 版 ZIP 缺少这些中间文件。已有 I 输入时也要在当前检出中生成本地 PHY 表。新建 I 则按[独立重建流程](y700_build/README.md#在空目录构建)执行，`pipeline.py` 已负责相机编译、审计及 `--rebuilt-i` 收据校验。

本次测试固定到 [I 版提交 5ec89c0](https://github.com/MrCashmere/Y700-macOS/commit/5ec89c0fac51f32ab9265ff08a7682025e01b318) 的一次具体构建。新构建会写入版本、日期等信息，即使同为 v0.14.9，文件也可能不同。先核对 [BASE_BOOT](y700_turnipmetal/boot_image.py) 和 [BASE_PROJECT](y700_turnipmetal/lab.py)。**任一项不符就停在 I 版**，保留现有包，检查基线和工具链。不要修改脚本里的预期摘要。

```bash
(
    cd "$out/combined"
    shasum -a 256 -c - <<'SUMS'
915d343fe1fb84841cf59318d70ea4401b4c5f749a89261b09a4466b5a593eee  EFI/DARWIN/BOOT.BIN
5b0f9d9cf5bbd826524b65bc11e7a0fc57a0f580dc66efa0291bb6ec80d2a957  project.packed
SUMS
)
```

在上述独立目录的 `latest/` 中，按第 2 步设置环境。从当前提交编译并审计一次相机。目标目录必须尚不存在，不能是链接。已有本地 PHY 表只复核，不覆盖。后续同一提交的试链接复用这份新对象。更换提交或工具链后应重新核对。

```bash
set -euo pipefail
test "$(git branch --show-current)" = main
test -z "$(git status --porcelain)"
out="$(cd .. && pwd)/peripheral-build/i"
test -d "$out/combined"
test ! -e "$out/camera"
test ! -L "$out/camera"
if [ -e y700_usb3/stock_phy.inc ] || [ -L y700_usb3/stock_phy.inc ]; then
    python3 -B y700_usb3/stock_phy.py --check
else
    python3 -B y700_usb3/stock_phy.py
fi
bash y700_camera/build.sh "$out/camera"
python3 -B y700_camera/audit.py "$out/camera"
```

首次构建时从[上游 v0.15.0 发布页](https://github.com/yzddmr6/onepluspad-2pro-macos/releases/tag/v0.15.0)下载以下三份文件。已有完整的 `../turnip-inputs/` 可跳过下载。`lab.py` 会先核对清单摘要，再按清单核对两个归档的长度与 SHA-256。

```bash
mkdir ../turnip-inputs
release=https://github.com/yzddmr6/onepluspad-2pro-macos/releases/download/v0.15.0
for file in prebuilt-manifest.json erhai-prebuilt-kernel.tar.zst erhai-prebuilt-userland.tar.zst
do
    curl -fL --retry 3 "$release/$file" -o "../turnip-inputs/$file"
done
```

先按[完整离线链接](y700_turnipmetal/README.md#完整离线链接)准备 Metal 构建环境与固定源码，执行 `python3 -Bu y700_turnipmetal/lab.py --tm03`。只有出现 `PASS exact I kernel collection before graphics swap` 和 `PASS offline link only, no EFI written` 才说明当前对象通过了这次试链接。试链接本身不验证新启动文件。

选择一个仓库外、尚不存在的候选目录。`--boot` 会链接、构建并回读，成功时输出 `PASS verified local candidate`。已有候选目录时跳过 `--boot`，将 `tm` 指向它。单独运行 `--verify` 仍需原工作目录和工具链。

```bash
tm=../turnip-build/TB322FC-TurnipMetal-03
python3 -B -u y700_turnipmetal/lab.py --tm03 --boot "$tm"
python3 -B -u y700_turnipmetal/lab.py --tm03 --verify "$tm"
```

### 5. 打包并从 ZIP 回读

I 版的 `bundle.py` 会检查 NativeAdrenoMetal。TurnipMetal 使用下列独立归档，保留 `boot-args.txt` 供回读。只收录四个指定文件，每次在新目录中创建 ZIP，避免带入旧条目。

```bash
dest=$(mktemp -d "$(cd .. && pwd)/tm03-XXXXXXXX")
pkg=TB322FC-TurnipMetal-03-readback.zip
(
    cd "$tm"
    shasum -a 256 -c SHA256SUMS
    zip -X -MM "$dest/$pkg" SHA256SUMS boot-args.txt \
        EFI/DARWIN/BOOT.BIN EFI/DARWIN/erhai-sensors.pack
)
(
    cd "$dest"
    shasum -a 256 "$pkg" > "$pkg.sha256"
    shasum -a 256 -c "$pkg.sha256"
    unzip -t "$pkg"
    unzip -q "$pkg" -d readback
    cd readback
    shasum -a 256 -c SHA256SUMS
)
python3 -B -u y700_turnipmetal/lab.py --tm03 --verify "$dest/readback"
printf '归档目录 %s\n' "$dest"
```

两个 EFI 文件均应显示 `OK`，最后一次回读应输出 `PASS BOOT.BIN`。外层 `.zip.sha256` 用于日后检查归档是否损坏。包内 `SHA256SUMS` 只覆盖两个 EFI 文件，`--verify` 还检查启动参数、Project 卷、代码签名和板级组件。实机显示、触摸和外设需要[另行验收](y700_turnipmetal/README.md#真机验收顺序)。

## Y700 Gen4 官方解锁

这是可选的设备操作。[联想第四代 FAQ](https://iknow.lenovo.com.cn/detail/429459) 已说明开放 Bootloader 解锁。**[ZUI 官网](https://www.zui.com/iunlock) 提示解锁会清空数据、无法回锁，设备将失去联想保修、FOTA 更新和 AI 功能。** 先将重要数据备份到平板之外并验证能恢复。仅为构建或校验 ZIP 时请停在上节。

1. 确认型号为 TB322FC。电脑安装 [Android SDK Platform-Tools](https://developer.android.com/tools/releases/platform-tools?hl=zh-cn)，只连接目标平板。若已在 Fastboot 界面看到 `DEVICE STATE - unlocked`，无需再次解锁。
2. 在原厂系统的开发者选项中开启 USB 调试并授权自己的电脑。若有 [OEM 解锁选项](https://source.android.com/docs/core/architecture/bootloader/locking_unlocking?hl=zh-cn)，按设备提示启用。用 `adb shell getprop ro.boot.bootload_sn` 读取本机 `Bootloader_SN`。已在 Fastboot 时可在本地查看 `fastboot getvar all`，依次拼接 `Bootloader_SN_Part1` 和 `Bootloader_SN_Part2`。普通序列号与此项分开填写，勿公开命令输出。
3. 登录 [ZUI 解锁页](https://www.zui.com/iunlock)，选择「拯救者 Y700 第四代 & 小新平板 Pro GT」，按页面提示获取本机的 `sn.img`。若页面提示当前系统版本不支持，停止操作，按提示联系指定服务站升级。不要混用其他设备的文件。
4. 进入官方邮件附件所在目录。若仍在 Android，运行 `adb reboot bootloader`。运行 `fastboot devices`，确认只列出目标机，并在平板上确认处于 Fastboot 且状态为 `locked`。目标不明或设备未识别时停止。
5. **下一步会改变设备状态并擦除用户数据。** 以本机收到的官方指引为准。若指引与官网「Lenovo 平板」教程一致，先执行 `fastboot flash unlock sn.img`。只有返回 `OKAY`、设备仍在等待下一步且官方指引要求时，再执行 `fastboot oem unlock-go`。按屏幕提示确认，等待重置完成。若报错或指引不一致，请停止操作。
6. 重启后再次进入 Fastboot，核对 `DEVICE STATE - unlocked`。解锁成功后仍需单独验证候选文件能否启动。`sn.img` 仅供本机使用，勿放入项目、归档或日志。

## 原厂校准数据对照表

**请用目标平板自己的 `persist` 分区备份提取校准参数。** 下表是这台 TB322FC 的示例。使用其他机器的数值可能导致自动旋转、亮度调节或接近检测异常。

<details>
<summary>查看 TB322FC 的 11 项校准示例</summary>

| 硬件 | 校准参数 | 原厂默认值 | 本机实际值 |
| --- | --- | ---: | ---: |
| 加速度计 ICM4X6XA | X 轴零偏 | 0 | 0.0203507 |
| 加速度计 ICM4X6XA | Y 轴零偏 | 0 | -0.195811 |
| 加速度计 ICM4X6XA | Z 轴零偏 | 0 | -0.138265 |
| 陀螺仪 ICM4X6XA | X 轴零偏 | 0 | 0.0219403 |
| 陀螺仪 ICM4X6XA | Y 轴零偏 | 0 | -0.013746 |
| 陀螺仪 ICM4X6XA | Z 轴零偏 | 0 | -0.00362599 |
| 环境光 MN78XXX | 比例系数 | 1000 | 938 |
| 接近传感器 | 接近阈值 | 2500 | 1743 |
| 接近传感器 | 远离阈值 | 1000 | 1117 |
| 接近传感器 | CTIR 配置 | 0 | 808 |
| 磁力计 MMC56X3X | 矩阵元素 2_2 | 1.019038 | 1.01904 |

</details>

1. 准备本机的原始 ext4 `persist` 备份，以及与固件匹配的 `vendor/etc/sensors` 目录。保留完整的 `config/` 和 `sns_reg_config`。
2. 在仓库根目录运行以下命令，替换三个示例路径。工具只读提取备份内的 `sensors/registry`，输出到一个新的私有文件。

```sh
python3 -B y700_sdhc/make_y700_sensor_pack.py \
  --vendor /path/to/vendor/etc/sensors \
  --persist /path/to/this-tablet/persist.img \
  --out /path/to/private/erhai-sensors.pack
```

将生成的 `erhai-sensors.pack` 与本机的 `BOOT.BIN` 配套放在 `EFI/DARWIN/` 下。请勿上传 `persist`、完整校准文件或本机更新包。详见[传感器配置](BUILD.md#传感器配置)和[组合构建](y700_peripherals/README.md#构建和检查)。

## 致谢与许可

「关于 Y700-macOS」列出 MrCashmere、Fish_Neko 和上游贡献者，提供项目链接、MITNC 全文和上游声明。

**特别感谢 GitHub 项目 [yzddmr6/onepluspad-2pro-macos](https://github.com/yzddmr6/onepluspad-2pro-macos) 及所有贡献者。** 本项目基于其原生 macOS 移植工作，沿用启动链、驱动框架、构建工具与测试方法。[上游源码版本](https://github.com/yzddmr6/onepluspad-2pro-macos/tree/190aa67ffd3069f0e4b33e0123f2e9b8c246e615) · [版权与来源](NOTICE) · [上游许可证](LICENSE)

MrCashmere 独立新增的板级适配、构建工具和测试中，文件头标有 `SPDX-License-Identifier: LicenseRef-MITNC-1.0` 的代码按 [MITNC 1.0](LICENSES/LicenseRef-MITNC-1.0.txt) 提供。该许可含针对 Anthropic 等特定主体的限制，属于[源码可见许可](https://github.com/the-shop/mitnc#readme)。可运行 `git grep -l 'SPDX-License-Identifier: LicenseRef-MITNC-1.0' -- 'y700_*'` 查看文件范围。

新加入的 [UniToolKit](UniToolKit/README.md) 中，文件头标有 `SPDX-License-Identifier: LicenseRef-MITNC-1.1` 的代码按 [MITNC 1.1](LICENSES/LicenseRef-MITNC-1.1.txt)（MIT + No Capture License）提供，其限制针对“对公开成果做非对称研究限制或 VIP 门控”的主体，并明确保留文本与数据挖掘权利；此前的 `LicenseRef-MITNC-1.0` 文件保持不变。

上游代码、补丁引用的原文、第三方实现和寄存器表沿用原版权及条款，详见 [LICENSE](LICENSE)、[NOTICE](NOTICE)、[第三方许可](y700-macos/LICENSES/) 和各文件标识。独立键盘使用 [MIT 许可证](Y700Keyboard/LICENSE)。本许可不授予分发系统镜像、固件、校准数据或合并二进制的权利。本项目与 Apple、Lenovo、Qualcomm 和 OnePlus 无官方关联。
