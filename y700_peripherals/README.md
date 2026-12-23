# Y700 F1.3 DP 离线合并构建

本目录在 `917f843` 的源码基础上，重新组合本机 E 镜像缺少的上游功能，并提供一套附加外设驱动。实测目标为国行 TB322FC，沿用项目的 elden 板级命名。原项目使用的 TB322FU 名称不能证明两种硬件的全部批次兼容。构建脚本覆盖主机模拟、编译、链接、签名和文件回读。实机记录单独列出。

## 版本与边界

| 构建 | 内容 |
| --- | --- |
| upstream | 保留 E 的原生键盘、背光、双口数据、刷新率和图形库。启用 917f843 的内置双麦、传感器与自动旋转、手电四档、旋转中的键盘区域跟踪、方向锁和关于信息。启用 b938cc8 的 TF 读写热插拔、s2idle、GPU 和 UFS 挂起、四向手动旋转和空密码账户小组件修复。沿用原账户策略。 |
| combined | 保留 E 的系统图形栈。单独放置 G7 实验插件，加入待机与调度优化、多档 DP、镜像触控、四向屏幕键盘及五项外设适配。仅此版本生成 F1.3 DP ZIP。 |

- [相机](../y700_camera/README.md) 按顺序使用 S5KJNS 或 GC08A8。PMIC 与背光共用互斥锁。图像方向、对焦、实测帧率、颜色和休眠恢复需要真机确认。
- [霍尔](Hall.h) 使用 SSC 的 hall SUID、按变化上报的 514 请求和 770 事件，检查两个必需字段、顺序和去抖。内核先遮断背光和触控，登录后的旋转服务仅在内屏单独在线时请求显示器睡眠。开盖只对先前由服务发起的显示器睡眠声明用户活动，不会解锁。检查 `sysctl machdep.y700_lid`、合盖极性和电源键兜底。未启用猜测的 AP 霍尔 GPIO。
- [DP](../y700_dp/README.md) 使用长边主口。R3.3 在一台 QHD 260 Hz 屏上实测 HBR3 四通道、1080p60 镜像。F1.3 DP 保留首选 1080p60，按 EDID 与实际链路筛选，增加 QHD 200/240 Hz 和 4K60 实验路径。4K 采用 RGB565 单缓冲。状态栏可核对驱动选择的信号和链路。高档位尚未实机验证。未开放 DP 音频和独立 USB3 原型。
- [双马达](../y700_haptics/README.md) 使用 AW86937 的单次 RAM 波形，键盘反馈默认关闭。验证命令见[包内说明](PACKAGE.md)。
- [被动模拟音频](../y700_headset/README.md) 支持两口分别申请，单次只给一路使用耳机编解码器。长边 DP 与短边耳机可分别申请。3.5 mm 端热插拔受芯片状态更新影响，未实现线控按键。

## Native Metal G7

F1.1 隔离保留的 [G7 集成](native_metal.py) 使用 [Native Metal v2](https://github.com/Xran66/Y700-macOS/tree/294c140a861aa4d09e6a4e0fb2c5a7c3ba032fef/native-metal) 的本地 arm64e 构建。该插件将 AIR 转换为 A830 的指令与命令流。G7 减少空命令批次的准备和清理请求，支持将有明确局部写入标记的 Managed NoCopy 缓冲区分两段清理缓存。外屏仍由显示驱动独立复制，性能、功耗和接坞停顿需分别实测。

- 在 TB322FC 上，F 版完整写回并读回了启动分区，第 42 秒执行 WindowServer，随后记录 SkyLight 的 `__WSSystemCanCompositeWithMetal_block_invoke` 触发 SIGABRT，206 秒仍没有 Dock 和 Finder。请勿再次刷入 F。具体是哪项插件初始化或能力检查失败仍待单独验证。
- F1.1 保留 E 的 `System/Library/Extensions/NativeAdrenoMetal.bundle` 及 Turnip 和原信任项。G7 与同级 `NativeAdrenoMetal.publish` 位于 `/opt/erhai/libexec/y700-g7/`，不会被系统当作默认图形栈。发布标记记录签名后程序的 SHA-256。请勿直接复制到系统插件目录。
- [离线验证](test_metal.py) 从最终 BOOT.BIN 解出插件与标记，配合已固定的本机验证器加载插件，把五个 AIR 程序的 A830 IR3 编译结果逐项比对，并测试缺失或过期的标记及新旧库混装。验证器、测试着色器和源码均不装进启动包。本机另核对了内核与 Rust 的 16 个方法号、21 组大小与对齐及 65 个字段偏移。
- 上述离线验证没有向真实 GPU 提交命令。另在一台 TB322FC 上刷入 F1.1 后，完整回读 1 GiB 启动分区，校验通过。第 42 秒启动 WindowServer，第 71 秒确认 loginwindow、Dock、Finder 和 SystemUIServer 同时运行。已实测进入桌面。登录后看到的崩溃报告早于 F1.1 启动，报告中 NativeAdrenoMetal 的构建标识与 G7 一致，调用栈命中 F 版的 SkyLight 故障位置。此结果仅覆盖默认系统图形栈。保留 R3.3 启动文件和传感器包用于恢复。

## 待机与调度

- [I3](../y700_refresh/f11.py) 在参考内核比对后替换亮屏活动策略，保留模式切换等情况的 96 帧保护。默认隐式 VSync 请求改成约 250 ms，连续满足稀疏条件后改为约 125 ms。显式请求、持续订阅、背光亮度和四档刷新率保持原策略。`sysctl machdep.sm8750_dpu_idle_counts` 给出内屏 VSync 及显示、存储、USB 累计中断数，不能直接换算功耗。
- [GPU 和 UFS](energy.py) 重新编译 I1 的稀疏休眠和存储 QoS 策略。默认配置、无近期输入且已有多次有效长休眠时，GPU 可以从 4 秒提前至 1.5 秒进入休眠。慢唤醒和失败保留保护。Power V2 将自动调频空闲模式的唤醒提频缩至一个调频窗口，保留触摸提频。UFS 两次连续空闲至少 30 ms 时将完成后的保护从 10 ms 缩短至 3 ms，保留在途请求的限制。构建使用 XNU [调度接口声明](https://github.com/apple-oss-distributions/xnu/blob/main/osfmk/kern/sched_prim.h)并核对 arm64e 对象、导出及认证重定位。
- [新调度服务](../y700_perf/daemon.cpp) 合并 V2 和 P1，预检登录、热状态、设备和旧服务。登录稳定 30 秒后仅在确认既有控制器的身份、锁和上限时接手。查系统日志中的 `Y700 perf: acquired controller` 才能确认接管。服务退出时检查限频状态并按条件恢复。不会修改 Data 中的旧服务文件。
- [I3 的 XNU 统计补丁](../y700_idle/prepare.py) 已通过独立函数测试。若未提供匹配的全内核构建，保留 E 的 XNU，不提供 irq8、ddr1、core3。可通过 `Y700_I3_BUILD` 和 `Y700_I3_SHA256` 同时指定按派生补丁序列重建的输出目录及核验过的内核摘要。本地 F1.1 未带这三项附加统计。
- 接坞仍需分步复现。R3.2 中两个初始化请求相隔 84 ms，首次请求约 92 秒后还有第三次请求，约 100 秒后才出现新键盘上下文。此前已有桌面超时记录。复合鼠标可单独触发键盘识别，先试空坞，再分开试原鼠标和键盘。

## 私有输入

使用 macOS、Xcode Command Line Tools、macOS 26.5 Kernel.framework 头、Python 3.11+、7zz 和项目的 LLVM 工具链。构建依赖已经复现的 E 工作目录。公开仓库不提供这些二进制文件。以下相对路径从仓库根目录开始。

- `../work/{builder,native-kexts,persistent-kexts,driver-inputs}` 对应 E 的工作树。构建在一次性副本中先重建 E，内核必须与基线逐字节相同。
- 需要 Git 历史中的 `91302ea:y700_dual/dual.c` 来复现原 E 内核。使用源码快照时可将 `Y700_E_DUAL` 指向这份旧文件，构建脚本将核对 SHA-256。完整组合包会重新编译当前的双口实现。
- `../bin` 放置 python3、7zz、clang、clang++ 和 llvm-* 包装器。原 E 使用的编译器需一致，新增跨对象回调使用 Apple Clang。
- `../project.img` 为匹配 E 的项目镜像，用于取得状态栏应用的资源和元数据。通过环境变量 `Y700_E_BOOT` 指定 E 的 BOOT.BIN，通过 `Y700_E_SHA256` 指定已确认的 SHA-256。也可使用 `../settings/candidate/E-dual-settings.BOOT.BIN` 和 `../peripheral-build/private/E.sha256`。
- 需要本机的 persist 备份、匹配的 vendor 目录及其中的固件。传感器和波形仅在本地生成，不能混用别的设备的注册表。
- F1.3 使用 `../integration/native-metal/g3-g5/g7/G7` 或 `Y700_G7_DIR` 指定的同版离线目录，需保留 SHA256SUMS、原签名、发布标记、离线测试和许可文件。校验清单固定在 [native_metal.py](native_metal.py)。请在可加载 arm64e 插件的 Apple Silicon Mac 上运行。
- `../integration/native-metal/g3-g5` 下还需提供与 [prepare.py](../y700_perf/prepare.py) 中的摘要相符的 `power-v2` 与 `soc-performance` 源文件。可用 `Y700_G3_G5` 指向本地副本。

## 构建和检查

在仓库根目录运行。可将 vendor 和 persist 路径替换为实际输入。相机构建会拒绝复用已有的源码暂存目录，重复构建时使用新的空暂存目录。

```sh
export PATH="$PWD/../bin:$PATH"
out="$(cd .. && pwd)/peripheral-build/f1.3-dp"
export Y700_BUILD_OUT="$out"
bash y700_perf/build.sh
bash y700_idle/test.sh
python3 -B y700_refresh/test_f11.py --objects
python3 -B y700_refresh/test_cursor_probe.py
python3 -B y700_peripherals/inputs.py --vendor /path/to/vendor --persist /path/to/persist.bin
ln -s ../private "$out/private"
bash check.sh
python3 -B y700_dual/test_handoff.py
bash y700_dual/test_loan.sh
bash y700_dual/test_ptn.sh
bash y700_dual/test_pan.sh
bash y700_dual/test_power_telemetry.sh
for part in peripherals camera dp haptics headset
do
    bash "y700_$part/test.sh" || exit 1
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
```

[project.py](project.py) 仅挂载提取到临时目录的 APFS 普通文件，更新应用、独立图形插件、调度组件和本地签名清单。卸载后仅在全新副本上[校正新增组件属主](project_owner.py)，核验其余项的元数据与文件内容，执行只读文件系统检查。[verify.py](verify.py) 重新打开输出文件，核对启动参数、内核模块、菜单语言资源、程序签名标识、原 Data 和系统信任层。[bundle.py](bundle.py) 仅收录两个 EFI 文件、校验值和附有 MITNC、G7 和 Mesa 许可文本的[实机验证说明](PACKAGE.md)，输出到 `../peripheral-build/f1.3-dp/Y700-Gen4-F1.3-DP.zip`。包内含单机数据，请勿上传。脚本不会连接平板或写入 ESP。

## 镜像触控与四向键盘

R3.3 的内屏在镜像时上下有黑边，落点随分辨率变化，拔线恢复。R3.4 同步更新 `sm8750-rotated` 和 `Y700Native.o`。请重新构建 `apps-exp`、项目镜像和内核。单独更新其中一端无法启用完整映射。对照构建 `upstream` 保留原 E 内核和旧版单屏协议。

- [桌面布局](../y700_native/DisplayGeometry.h) 按内屏的实际旋转角、当前桌面逻辑尺寸和屏幕原点换算系统键盘 `PanelFrame`。AppKit 的主屏左下原点转换为内屏左上原点。旧的 1520×952 仅用于传递归一化键盘区域。270° 保留旧编码。扩展桌面仅处理与内屏相交的部分。
- [镜像视口](../y700_native/TouchMap.h) 只在内屏属于镜像组时按源桌面比例推算。横屏 3040×1904 等比居中显示 16∶9 内容时上下各留 97 像素，竖屏时上下各约 985 像素。二者是估算值，不能证明系统实际绘制了多宽的黑边。默认适配黑边，可改为全屏。
- F1.2 的自动方向策略在内屏跟随未旋转的外屏时先旋转直触报告，其他拓扑保留原生轴。已在 90° 横屏观察到顺向预旋转和 97 像素留边，用户仍反馈方向异常。可从状态栏「更多」按内屏朝向分别选择原生、顺向或逆向预旋转。归一化后旋转，最后映射回各自的 SPI 轴范围。直触和键盘指针分别换算。
- [键盘转换](../y700_builtin/builtin.h) 要求系统键盘已启用、进程可见且保存的范围有效。0° 单屏默认使用原生触摸。旋转后的单内屏若小键盘占屏幕不到一半，且同进程可见窗口完整包含保存范围，允许按小范围转换。窗口列表本身不可用时也仅在这一条件下允许沿用小框。明确隐藏、透明、窗口列表为空或范围冲突时停用。其他情况仍要求保存框和窗口重叠双方面积至少各一半，只处理交集。只在非镜像旋转方向提供「键盘使用桌面坐标」，默认关闭。显式工程模式设置优先。
- F1.2 实机出现横屏键盘错位，竖屏正常。驱动计数累计为直触 260、键盘转换 0、过滤 1。`keyboard` 在发送指针报告前累计，0 表明截至这条记录没有进入键盘转换分支。未采集按键和落点，无法由此判定具体是哪项窗口条件未满足。左上角常驻箭头的来源也未确定。
- [触控处理](../y700_native/Router.h) 过滤从黑边开始的接触。已按下的拖动越过画面边缘时停在边缘。切换视口时用原触控驱动的取消事件结束旧直触，旧 ID 抬起前不会重新转成按下。手写笔靠近时暂停键盘转换。视口和键盘信息各自 1.8 秒未刷新会过期，解除镜像时主动清除视口。

### F1.3 本机对照

状态栏「更多」提供「触控与光标状态…」。打开菜单时无需连接电脑。仅主动打开报告时读取下列两项。累计值来自不同线程，未对齐到同一帧。

| 只读接口 | 如何解读 |
| --- | --- |
| [machdep.y700_touch_path](touch_status.h) | direct、keyboard、filtered 为三种起按的累计值。enabled 表示键盘区域配置仍有效。mirror 表示视口补偿仍有效，原生全屏镜像时可为 0。rotation 和 axes 为最近视口角度与轴模式。计数无法证明应用收到输入。 |
| [machdep.y700_cursor_path](../y700_refresh/cursor_probe.cpp) | layer 表示最近明确提交的内屏光标层，dpu 表示最近被接受的显示或隐藏指令。0 未知、1 隐藏、2 显示。省略光标层时保留上一次状态。failed 包括普通翻页失败，boot 统计回到启动帧缓冲的次数，可能同时计入隐藏。 |

左上角箭头出现时，可对比旋转前后两次读数。若图层已隐藏但 DPU 仍显示并伴随失败增加，优先查光标提交路径。若双方都要求隐藏仍可见，需另查主画面合成及硬件残留。这些值均为软件记录，不能当作硬件实际像素或指针事件。

[内屏镜像源试验](PanelMirror.h) 由用户点击启动，单独运行一份已签名的状态栏程序，仅执行试验分支。约 90 秒内等到恰好一内一外两块清醒屏幕、镜像关系和内屏方向稳定约 2 秒后，才请求一次 `kCGConfigureForAppOnly`。回读确认后保持约 65 秒，期间拔屏、旋转、锁屏或取消会提前结束。程序退出时由系统恢复会话配置。不强制分辨率、刷新率或方向，不把扩展桌面改为镜像。内屏为源时默认原生轴和全屏，单独保存校准值。未连接屏幕时可预设外屏为源的参数。
- 内置服务在用户登录后工作，包含该会话的锁屏。首次登录界面不在覆盖范围。系统若保留 `local.y700.LockKeyboard.plist`，会继续停用内置键盘转换。此时镜像视口仍可单独生效。非居中拉伸、系统已自行补偿黑边、键盘偏好未及时更新等场景需要另行验证。

`bash check.sh` 包含[镜像切换模拟](test_mirror.c)、[旋转服务模拟](../y700_native/test_geometry.cpp)和[触控集成测试](../y700_native/TestTouchMap.h)。覆盖四方向、缩放、负屏幕原点、镜像和单屏各九个目标及九个键盘位置、贴边、换指和拔线取消。实机按[触摸验收步骤](PACKAGE.md#镜像触摸与键盘验收)复核。

## USB 交接检查

R3 在编译后逐个检查主机与设备对象，打包前再次核验最终内核中的交接接口和启动参数。[交接回归](../y700_dual/test_loan.sh) 使用真实的主机决策分支，检查拒绝、拔插、角色交换和回收失败。[中继器测试](../y700_dual/test_ptn.sh) 覆盖标识不符、写入失败和原值恢复。SE5 互斥仅覆盖本机内核的 PTN3222 及 DIO4480 / FSA4480，另检查 GENI 是否空闲。

### 排查接坞后输入停顿

R3 实机的接坞会话中，约 1 秒已识别 6 个 USB 设备。第 1、31、61 秒的中断送达计数分别为 221、4517、4767。键盘类型记录已有 ANSI 项，时间线同时出现键盘初始化。现有记录无法判断在输入分发的哪一步停顿。

R3.1 在主机接管后的前两分钟复用原有 xHCI 采样，每 5 秒最多写一条 `Y700 dock`，每轮至多 24 条。只记录汇总状态，不记录按键、坐标和设备标识。测试时每隔几秒触摸一次屏幕。拔坞后对照同一轮会话的 `devices` 和累计中断 `irq`。

- `touch-progress=1` 表示自上次采样以来，触摸报告处理函数有进入或返回。它不能证明桌面收到输入。
- 连续多次 `touch-progress=0 dispatch-busy=1` 表示同一次触摸处理长时间没有返回。若两项都为 0，需结合测试时是否确实触屏，检查触屏中断和上报。
- 设备数稳定、中断持续增加、触摸报告持续返回时，优先检查 HID 事件分发、键盘初始化及 WindowServer。

R3.1 实机复测时，第 1 秒枚举 3 台设备，第 2 秒已有 6 台。第 5.4 秒至第 116 秒，累计中断从 464 增至 5142。去重后的 23 个采样间隔中有 16 个检测到触摸报告处理进展，23 个采样点均为 `dispatch-busy=0`。触摸和键鼠约两分钟后一起恢复，期间的触摸集中执行。两次键盘初始化请求相隔约 95 秒，第二次请求约 2 秒后出现新的键盘上下文，随后还出现 WindowServer 超时记录。事件按关键词分类，只能用于对齐时间，无法据此认定某次调用持续了 95 秒。

R3.2 在未连接电脑、仅插长边扩展坞时也会停顿。第 2.1 秒枚举 6 台设备，打开 5 个 HID 接口。13 个采样间隔内有 8 次触摸处理进展，均未观察到处理函数一直未返回。系统还记录到 WindowServer 单线程在 180 秒窗口内 CPU 使用率高于 50%，该窗口也包含接坞前后的时间，不能单独确定原因。R3.3 仅修正外屏解析和诊断，保留原有键盘类型、设置助理和全部 HID 接口。下一轮可先单插空坞再分别接入鼠标和键盘，记录每一步到首次正常响应的时间，分开核对主机切换和 HID 设备加入的影响。

R3.2 的两次键盘初始化请求仅相隔约 84 毫秒。各轮间隔不一致，不能由此推断存在固定的 95 秒超时。F1.2 调整了触控路由，接坞停顿仍需单独排查。

## 代码来源

MrCashmere 独立新增且标有 `LicenseRef-MITNC-1.0` 的代码采用 [MIT No Claude 1.0](../LICENSES/LicenseRef-MITNC-1.0.txt)。上游和第三方保留原有许可与作者声明，参考[双摄来源](../y700_camera/NOTICE.md)、[外显补丁和许可证](../y700_dp/README.md)、[音频参考](../y700_headset/README.md)和[马达硬件参考](../y700_haptics/README.md)。外设补丁仅在临时副本内应用。
