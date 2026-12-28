# Update History

[返回 README](README.md) · [H 版实机验证](README.md#h-版实机验证) · [已知问题与临时处理](README.md#已知问题与临时处理)

以下按版本从新到旧排列。E 至 I 的实机记录来自国行 TB322FC，最早的 TB322FU 数据单独列出。启动时间从内核启动算起。外屏数据以当次接线和显示器为准。

> **请勿刷入 F 版。** 该版本的 WindowServer 启动失败。后续 F1.1 已恢复桌面图形栈。

## 项目源码 1.0.0（非系统发布）

- 根 `VERSION` 标记项目源码为 **1.0.0**。`CANDIDATE_VERSION` 单独固定默认可匹配的系统候选为 **0.17.1 / TM03**；未提升设备端版本或安装包匹配版本。
- `UniToolKit/VERSION` 为 **0.17.2**。`candidate-status` 默认只读查询 1.0.0；显式 `--version 0.17.1` 查看历史候选。打包/预检的版本匹配仍为 0.17.1。历史 0.17.1 工具 ZIP 仍须显式指定旧工具版本核验。
- 源码入口 `lab.py` 无参数只显示 TM100 1.0.0 帮助；新源码参数无需 `--tm100`。显式 `--tm03` 和旧 `--host-only` 回归仍可使用。
- 这是第七轮源码版本与默认入口整理，不是镜像、刷机包、Git 标签或 GitHub Release。工具检查不能证明完整 CI、目标运行或真机安装通过。

## I · v0.17.1 内屏启动修复与 UniToolKit 0.17.1

- 修复 TB322FC 在默认切换到 165 Hz 时因计数使能读零而导致的 WindowServer 退出。双路帧与扫描行必须同时推进，单路停滞、回退或带宽申请后状态改变仍会中止切换。
- 一台 TB322FC 上的本地补丁版已完成启动和切档。v0.17.1 标签构建的实机验证待完成。
- UniToolKit 默认核对 0.17.1 候选。核对或打包 0.17.0 候选时须显式传入 `--version 0.17.0`。两个版本均未开放机内 OTA 写入。

## I · v0.17.0 源码候选与 UniToolKit 0.17.0

- `v017-y700` 汇集 v0.16 的 A、B 类与 v0.17 中适用于 FC 的独立改动。保留 26C62、原厂固件和校准、双屏、双口与 TM03 原始上游输入。
- 改善内外屏故障定位、音频和相机同步、视频坏帧恢复、电池通知、触控与 UFS。Wi-Fi 和蓝牙的源码回放与现有无线对象分开验收。
- 新计算、纹理和光栅插值代码仅用于[配对源码验证](y700_turnipmetal/metal_candidate/README.md)。多环公平调度仍是独立模型。没有开放 Metal 4 或系统 OpenGL/OpenCL。
- 工具包重建时核对提交内容、两层清单和外部说明，解压后执行完整测试并再次归档。未交付系统镜像或刷机包。发布后实测发现部分设备在内屏切档时无法进入桌面，修复见 v0.17.1。

## I · v0.15.0 与 UniToolKit 0.15.0

- 默认使用 [TurnipMetal 03](y700_turnipmetal/README.md)。内屏增加双 VIG 缩放、光标同址刷新和深睡恢复。外屏在确认锁存或停流后归还缓冲，接坞时保护自动休眠。
- 系统和 [UniToolKit](UniToolKit/README.md) 同步到 0.15.0。系统仍为 I 系列，OTA 按设备树版本核对本地驱动。历史 v0.14.9 包保留独立回读能力。
- 版本切换前的 A16 提交 `ba5f15c` 通过 121 项公开主机检查、两次试链接和 12 份启动文件回读。真机启动、画面和功耗仍待实测。

## I · v0.14.9 与 TurnipMetal 02

[I 版基线](https://github.com/MrCashmere/Y700-macOS/commit/5ec89c0fac51f32ab9265ff08a7682025e01b318) · [TurnipMetal 02](https://github.com/MrCashmere/Y700-macOS/commit/7220d928793be5c17d6b52903badfc2c4cf675ee) · [实机记录](y700_turnipmetal/README.md#首次实机启动)

- I 版加入 USB 外设与等时音频传输修复。默认构建保留原图形组件。
- TurnipMetal 02 采用 v0.15.0 图形栈，保留 Y700 固件、内屏四档、DP 和外设驱动。修复窗口服务显存预留参数，实机确认预留 1536 MiB。
- TB322FC 16 GB / 512 GB 从 H 升级后进入桌面，内屏首次 UBWC 翻转和触摸通过验收。其余容量组合、全新安装、DP 压缩输出和持续渲染性能仍待实测。

## H · v0.14.8

[发布 · 3f359fa](https://github.com/MrCashmere/Y700-macOS/commit/3f359fa16c2b7eb0ffe97ef742739fb05185d8b7) · [实机记录](README.md#h-版实机验证)

- 保留 E 的桌面图形栈，接入长边两通道 DSC 8 bpp、DP 音频和 USB 3.2 Gen 2 共存路径。
- TB322FC 已进入桌面并通过启动卷回读。三项共存、双口切换及接坞输入停顿仍需实测。

## G · v0.14.7

[发布 · a1ccae3](https://github.com/MrCashmere/Y700-macOS/commit/a1ccae3e97320625aeb456df94f9ed8e061ca882) · [版本校验 · cb7068b](https://github.com/MrCashmere/Y700-macOS/commit/cb7068b72d2f68e05cb3d89978ed2cb05b04679f)

- 设备树、项目镜像、菜单栏和本地驱动使用统一版本号。「关于 Y700-macOS」列出 MrCashmere、Fish_Neko 和上游贡献者，提供项目链接、MITNC 全文与上游声明。
- 默认勾选「优先以内屏为镜像源」，两屏稳定镜像后自动尝试切源，扩展桌面不受影响。关闭选项后由系统选择。手动切源恢复触摸的实测来自 F1.3 DP。
- 恢复 R3.3 单屏键盘规则。仅在内屏 270°、1520×952 逻辑点且系统屏幕键盘运行等条件下尝试转换。保留「屏幕键盘指针转换」开关和「触控与光标状态…」诊断。左上角箭头的来源未确定。
- 普通 G 版通过 1 GiB 启动卷回读。第 42 秒启动 WindowServer，第 116 秒观察到 Finder、Dock 和 SystemUIServer。末次采样累计 28 次原生起按，键盘转换与过滤均为 0 次。自动切源、键盘实际落点和 4K60 当时尚未确认。

## F1.3 DP · 外屏高刷新率

[驱动提交 · 3abc837](https://github.com/MrCashmere/Y700-macOS/commit/3abc837dfcae9f3a7d8718d8c8b3d2c49122a6f4) · [显示模式与链路](y700_dp/README.md#支持范围与离线核验)

**长边 USB-C 四通道直连实测 2560×1440、240 Hz。** 这项记录只覆盖外屏信号刷新率，未测应用渲染帧率，也未覆盖双通道 DSC、DP 音频与 USB Gen 2 同时工作。1 GiB 启动卷完整回读通过，第 43 秒启动 WindowServer，第 102 秒检测到 Finder、Dock 和 SystemUIServer。

| 外屏分辨率 | 验证情况 |
| --- | --- |
| 1920×1080 | 默认优先 60 Hz，R3.3 已实测镜像出图。同屏 EDID 回放还保留 240 Hz。 |
| 2560×1440 | **240 Hz 已实机验证**。同屏 HBR3 四通道回放还提供 60、120、144、200 Hz。260 Hz 超出当前传输单元预算。 |
| 3840×2160 | **4K60 待实测**。仅在显示器声明兼容 RGB 时序且链路满足要求时提供。RGB565 存储可能出现色带。 |

状态栏显示分辨率、标称刷新率、链路速率和通道数。FB 565 和 FB 8888 表示帧缓冲格式。QHD、4K 均使用单缓冲，可能撕裂。

外屏为镜像源时，手指由左下滑向右上，画面轨迹却从左上走向右下。手动改用内屏为镜像源后触摸恢复正常。这次对照促成了 G 版的默认切源策略。

## F1.3 · 旋转键盘与光标诊断

[触控提交 · 5adc052](https://github.com/MrCashmere/Y700-macOS/commit/5adc05265bc9a01d84e970522b07d20493e2c45f)

按镜像源和内屏方向分别保存补偿设置，加入限时的内屏镜像源试验。单屏 0° 使用原生触摸，其他方向按保存的系统键盘范围转换，倒置竖屏可试用桌面坐标。光标诊断记录起按路径、内屏光标层提交和 DPU 指令，不采集轨迹、按键或画面。该阶段只完成离线验证。

## F1.2 · 镜像触控与屏幕键盘

[触控配置 · 1fcadf7](https://github.com/MrCashmere/Y700-macOS/commit/1fcadf763c78e3cf66cefa574cda68bb48f03d26) · [实机记录 · fae53ad](https://github.com/MrCashmere/Y700-macOS/commit/fae53ad806fd580902b0b675973966f45e56cc70)

通过 1 GiB 启动卷回读，第 42 秒启动 WindowServer，第 100 秒检测到 Finder、Dock 和 SystemUIServer。该版按内屏方向保存镜像旋转补偿和触控范围。系统键盘的可见窗口与保存区域需要重叠，无法确认窗口或面积过大时保留原生触摸。新增驱动计数，不保存触点坐标或按键。

| 采样阶段 | 原生起按 | 键盘转换 | 过滤 | 现象 |
| --- | ---: | ---: | ---: | --- |
| 刚进入桌面 | 31 | 0 | 0 | 尚未接屏，不能判断镜像输入 |
| 首次接屏前至拔线前 | 77 → 134 | 0 → 0 | 0 → 1 | 90° 横屏已启用顺向预旋转，拖动方向仍异常 |
| 后续单屏采样 | 260 | 0 | 1 | 左上角残留箭头。竖屏可输入，横屏落点偏移，倒置竖屏出现绕中心对称的落点 |

0° 下屏幕与触摸屏原始轴一致。驱动计数未显示大批起按被转为指针，无法据此判断桌面收到的坐标。可见窗口校验是否导致键盘补偿停用，当时尚未确认。

## F1.1 · 恢复桌面与亮屏待机优化

[图形与电源提交 · 8788abc](https://github.com/MrCashmere/Y700-macOS/commit/8788abc2cf817718c9291ea408315e684508c461)

通过 1 GiB 启动卷回读，第 42 秒启动 WindowServer，第 71 秒确认 Finder、Dock 和 SystemUIServer 运行。登录后出现的崩溃报告按时间、插件版本及调用栈核对，来自上一次 F 版启动。

恢复 R3.3 的 Metal 插件和 Turnip。G7 与发布标记留在独立测试目录，系统不自动加载。保留 F 的多档 DP 和 R3.4 的镜像触控、四向键盘。

| 优化 | F1.1 的实现与限制 |
| --- | --- |
| [I3 亮屏待机](y700_refresh/f11.py) | 保留四档刷新率。隐式 VSync 请求保活约 250 ms，满足稀疏活动条件后缩短到约 125 ms。持续订阅和校准保护保留。加入内屏与中断计数。 |
| [I1 及 Power V2](y700_peripherals/energy.py) | GPU 只在已确认多次有效长休眠且近期无输入时提前休眠。自动调频下缩短唤醒提频窗口。UFS 仅缩短连续稀疏 I/O 完成后的延迟保护时间。 |
| [V2 和 P1 调度](y700_perf/daemon.cpp) | 等待登录和采样稳定，核对旧服务后由单一控制器调度。温控和低电量限制优先。交接条件不满足时不接管。 |
| [XNU 统计](y700_idle/prepare.py) | I3 的 DDR 和单核计数补丁已适配并做函数级测试。本包使用原 XNU，未启用这些统计。 |

当时还需核实调度接管、存储读写与唤醒、接坞响应和同亮度同刷新率下的功耗。镜像时内屏左半侧难以起按，向左滑动时画面向下移动。拔屏并关闭键盘后，单指仍能带动箭头，再次旋转后恢复。

## F · Native Metal G7 与多档 DP

[图形提交 · d4407a7](https://github.com/MrCashmere/Y700-macOS/commit/d4407a7f2ebc13b51953a385010999123b843019) · [插件来源](https://github.com/Xran66/Y700-macOS/tree/294c140a861aa4d09e6a4e0fb2c5a7c3ba032fef/native-metal) · [隔离验证记录](y700_peripherals/README.md#native-metal-g7)

**启动失败。** TB322FC 的启动卷回读正确，但启动进度条停滞。WindowServer 在 SkyLight 的 `__WSSystemCanCompositeWithMetal_block_invoke` 中收到 SIGABRT。第 206 秒仍无 Finder 和 Dock。单独加载插件与编译着色器未能覆盖系统合成器初始化。

## E 合并版 · R3.4 至首版

| 版本 | 更新与实机记录 |
| --- | --- |
| [R3.4 · 44b3bbd](https://github.com/MrCashmere/Y700-macOS/commit/44b3bbdd50ea52e51e91e7dcf5ab9b53fc13667c) | 根据镜像桌面比例补偿内屏黑边，按四个方向换算键盘位置。[触点回放](y700_native/TestTouchMap.h)通过，实际落点当时待测。 |
| [R3.3 · 86415b0](https://github.com/MrCashmere/Y700-macOS/commit/86415b0e1988d35cedb36c88a0090e66b38a97db) | 兼容带零填充的 DisplayID 1.2。通过 1 GiB 启动卷回读，第 42 秒启动 WindowServer，第 71 秒进入桌面。长边直连 2560×1440 260 Hz 显示器，正反插均完成 HBR3 四通道训练，实际镜像信号为 **1920×1080 60 Hz**。内屏上下出现黑边和触摸偏移，拔线恢复。 |
| [R3.2 · 4cc0250](https://github.com/MrCashmere/Y700-macOS/commit/4cc025047ae46d266590d70260edc5bffd813bd2) | 为独占四通道增加组合 PHY 冷启动检查。AUX 可用后遇到 EDID 解析失败。仅接长边扩展坞也复现输入停顿，2.1 秒已枚举 6 台设备。 |
| [R3.1 · 200c4df](https://github.com/MrCashmere/Y700-macOS/commit/200c4dfd433adc406d0784da43eb5c27100090ec) | 长边开关 ID 与 DIO4480 一致，加入对应 AUX 和被动耳机处理。长边直连时 AUX 开关已切换，组合 PHY 仍忙。短边接电脑、长边接坞后约 2 分钟触摸与键鼠一起恢复，积压的触摸集中执行。 |
| [R3 · 0e2d551](https://github.com/MrCashmere/Y700-macOS/commit/0e2d5516622248097b7f373be2e71569ffa67346) | 统一主机和设备端交接接口，限制重试，调整 AUX 切换与 PTN3222 调谐。约 1 秒枚举 6 台设备，拔坞后电脑重新识别平板。接坞时仍有输入停顿。 |
| [R2 · 91302ea](https://github.com/MrCashmere/Y700-macOS/commit/91302eaf9eb7cca902a1af8ba29ef7fc96952405) | 调整 DWC3 停机顺序和双口供电检测。单插、双插均恢复充电，长边坞有电但键鼠无响应。第 42 秒启动 WindowServer，第 70 秒检测到 Finder 和 Dock，第 360 秒通过启动健康检查。 |
| [E 首版 · 897bfde](https://github.com/MrCashmere/Y700-macOS/commit/897bfde9bc2eafb41ecf91642cdbd215c64a83a3) | 合入 11 项板级功能，增加前后摄像头、磁吸合盖、DP、双线性马达和 USB-C 模拟音频。五项驱动完成主机模拟、arm64e 编译与内核集合链接。实机启动 WindowServer，接坞时 DWC3 交接在 `gadget-release` 超时。 |

R3 和 R3.1 的实机记录均在第 42 秒启动 WindowServer、第 71 秒进入桌面、第 360 秒通过启动健康检查。R3.2 同样在第 42 秒启动 WindowServer、第 71 秒进入桌面。接坞停顿期间 USB 中断和触摸报告仍有进展，各轮键盘初始化间隔不同，未发现固定超时的证据。详见[接坞诊断](y700_peripherals/README.md#排查接坞后输入停顿)与[直连记录](y700_dp/README.md#tb322fc-直连记录)。

这一系列还补读了外屏驱动注册前的端口事件，切换失败后限次重试。模拟耳机切换时复核插入状态。前后摄独立探测，后摄对焦器首次未应答时可退回固定焦。霍尔订阅失败后退避重试，左右马达分别检查状态，合盖中止反馈。

[R3 许可更新 · 3a19357](https://github.com/MrCashmere/Y700-macOS/commit/3a19357a40bbde58b79620193e4a8d67ff1442e1) 对 MrCashmere 独立新增且明确标记的代码采用 MITNC 1.0，既有版本、上游和第三方材料保留各自许可。

## TB322FU · 板级功能同步

[双麦、旋转与手电筒 · 917f843](https://github.com/MrCashmere/Y700-macOS/commit/917f84359349d8ea928efa47267408c0a13eea2c) · [TF 卡、休眠、刷新率与输入 · b938cc8](https://github.com/MrCashmere/Y700-macOS/commit/b938cc858f78b403bd1de1c015c6cd34acc03eb3)

原 v5 构建入口为 [y700_sdhc/build.py](y700_sdhc/build.py)。E 版合入时同步更新内核、启动参数、菜单栏和旋转服务。下表记录当时的验证范围。

| 模块 | 变化 | 验证范围 |
| --- | --- | --- |
| [内置双麦克风](y700_sdhc/build.py) | 调整 SoundWire 采集通路、偏置和增益，使用 AMIC1 和 AMIC4 | 已检查驱动对象和最终内核，未评估不同场景下的录音质量 |
| [自动旋转](y700_builtin/service.py) | 四向自动旋转，旋转后重新检查屏幕键盘转换条件 | 已验证[配置生成工具](y700_sdhc/make_y700_sensor_pack.py)在测试机备份上的输出，其他设备需使用自己的校准 |
| [手电筒](y700_sdhc/torch_priv.cpp) | 菜单栏提供关、低、中、高四档，允许管理员或本机当前登录用户控制 | 主机模拟测试覆盖访问判断，未测持续照明时长 |
| [TF 卡](y700_sdhc/sdhc.cpp) | 接入 SDCC2，处理插拔、读写、弹出和唤醒后重新识别 | 主机测试覆盖时钟、引脚配置、卡容量和 CID 解析 |
| [休眠](y700_sdhc/build.py) | 启用 s2idle 和 GPU、UFS 休眠断电路径，保留电源键唤醒 | 已检查启动参数。断电、存储恢复和待机功耗需实测 |
| [刷新率](y700_refresh/) | 提供 60、90、120、165 Hz 四档，默认 120 Hz | 已检查四档时序。下方的拖窗数据来自 120 Hz 模式 |
| [双 USB-C](y700_dual/dual.c) | 纯供电的 PD/PPS 充电器不再占用共享数据通道，另一口可供外设使用 | 模拟充电器与鼠标同时连接、重复通知和拔插 |
| [菜单栏](y700-macos/userland/menubar/) | 提供四向手动旋转、方向锁定和手电筒控制，更新 Y700 关于页、项目链接和中英文界面 | 已核对中英文资源。原有功率逻辑经过 453 组读数回放 |
| [原生键盘](y700_builtin/builtin.h) | 桌面和锁屏共用触控区域判断，锁屏保持当前方向。关闭键盘后恢复原区域的多点触控 | 桌面关闭及重开已实测。横屏锁屏需与不同缩放模式分别验证 |
| [小组件](y700_sdhc/aks_unlock.cpp) | 处理空密码账号首次登录后仍显示占位内容的问题 | 模拟测试覆盖空密码与受密码保护的账号。尚未逐个验证小组件 |

## TB322FU · 初版实机记录

[初版移植与键盘 · e1020c3](https://github.com/MrCashmere/Y700-macOS/commit/e1020c3106948166463738fe5f19747bd3a8144a) 基于上游 v0.14.0。下列记录来自原 TB322FU 项目。

| 功能 | 在测试机上的表现 | 实现 |
| --- | --- | --- |
| 显示 | 1904 × 3040 原生面板，横屏 270°，2 倍缩放，物理刷新约 120 Hz。硬件同步翻页后，手动拖窗未再观察到撕裂 | [显示适配](y700_display/) |
| 触摸 | 统一按下和移动的坐标换算，修正物理尺寸。重复点击和拖动通过实测 | [触控适配](patch_y700_touch.py) · [坐标验证](analysis_y700/verify_touch.py) |
| 双 USB-C | 两口共用一个数据控制器。长边接坞期间，短边电脑的数据连接会暂停。拔坞后可恢复 | [角色切换](y700_dual/) |
| 背光 | 可从系统调节亮度，滑块最低档仍可见，关屏独立处理 | [AW99706A](y700_av/backlight.cpp) |
| 内置扬声器 | 两颗 AW88461，经第二路 MI2S 的 SD1 播放 48 kHz 双声道。保留额外衰减 | [音频适配](y700_av/) |
| 实体按键 | 修正音量加减反向。关闭整机睡眠时，短按电源键熄屏，再按唤醒 | [按键映射](y700_input/build_input.py) · [电源策略](y700_power/) |
| 横屏键盘 | Y700 Keyboard 1.3.1 支持简体拼音和 ABC，处理重新聚焦后才能组词的问题，菜单栏仅显示键盘图标 | [源码与使用说明](Y700Keyboard/) |

### 120 Hz 模式下的拖窗帧率

相同的 AppKit 窗口移动测试中，更新前测得 **43.0 FPS**，启用硬件垂直同步和翻页后三轮平均 **109.3 FPS**。三轮记录到的 1,332 帧均由显示控制器翻页，未回退到 CPU 复制。

| 更新前 | 第 1 轮 | 第 2 轮 | 第 3 轮 |
| ---: | ---: | ---: | ---: |
| 43.0 FPS | 103.2 FPS | 110.1 FPS | 114.6 FPS |

面板扫描频率和应用交付新帧的速率是两项不同的指标。结果来自单台设备的短时测试，不能保证每个应用持续达到 120 FPS。[测试方法、原始数据与限制](y700_display/README.md)
