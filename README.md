# macOS on Lenovo Legion Y700 Gen 4

联想拯救者 Y700 第四代（elden / Snapdragon 8 Elite）的实验性 macOS 移植。当前主线为 **[I 版 · v0.14.9](VERSION)**，目标机型为国行 TB322FC。

> **[TurnipMetal 02](y700_turnipmetal/README.md#首次实机启动)** 已合入主线。在一台 TB322FC（16 GB / 512 GB）上，Adreno 830 启动成功，内屏确认 1904 × 3040 UBWC 压缩帧，机主确认桌面和触摸正常。DP 压缩路径仍待实测，QHD / 4K 默认复制，直扫需单独开启。
>
> I 版默认构建仍使用 NativeAdrenoMetal。要构建 TurnipMetal v0.15.0 预览图形栈，请按[本地构建和回读说明](y700_turnipmetal/README.md#本地构建和回读启动候选文件)运行 `y700_turnipmetal/lab.py --boot`。仓库不提供启动镜像。

[构建指南](y700_peripherals/README.md#构建和检查) · [外设验收](y700_peripherals/PACKAGE.md#外设验收) · [显示验收](y700_peripherals/PACKAGE.md#显示与待机验收) · [原厂校准](#原厂校准数据对照表) · [Update History](UPDATE_HISTORY.md) · [致谢与许可](#致谢与许可)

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

240 Hz 指外屏信号刷新率，应用帧率需另测。1440p 和 4K 使用单缓冲，画面可能撕裂。4K 的 RGB565 帧缓冲可能产生色带。当前未开放 1440p 260 Hz。

## 已知问题与临时处理

- **[接坞后输入停顿](y700_peripherals/README.md#排查接坞后输入停顿)** 尚未解决，即使系统已识别 USB 设备，触摸和键鼠也可能暂时无响应。拔坞前请先在系统中弹出外接存储。
- **[镜像触控方向异常](y700_peripherals/README.md#镜像源与直触)** 仍需复测。默认勾选「更多 → DP 镜像触控 → 优先以内屏为镜像源」。若拖动方向颠倒，可手动将内屏设为镜像源。自动切源可能短暂闪屏，扩展桌面不触发切源。
- **[屏幕键盘落点偏移](y700_peripherals/PACKAGE.md#镜像触摸与键盘验收)** 需复测横屏、倒置竖屏、锁屏和不同缩放。指针转换仅适用于 270° 单内屏、1520×952 逻辑点的系统屏幕键盘。手写笔靠近、开启切换控制或存在独立 LockKeyboard 启动配置时，转换会暂停。键盘外误触时，可在「更多」取消勾选「屏幕键盘指针转换」。
- **左上角残留箭头** 的来源尚未查明。「更多 → 触控与光标状态…」可查看镜像源和起按计数，不记录落点、按键或画面。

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
- **单独使用键盘**　[Y700 Keyboard](Y700Keyboard/README.md) 支持简体拼音和 ABC，可单独构建。
- **调试环境**　调试构建可开启 USB Shell 和 HID 输入。只连接可信电脑，勿在此类配置上处理敏感数据。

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

上游代码、补丁引用的原文、第三方实现和寄存器表沿用原版权及条款，详见 [LICENSE](LICENSE)、[NOTICE](NOTICE)、[第三方许可](y700-macos/LICENSES/) 和各文件标识。独立键盘使用 [MIT 许可证](Y700Keyboard/LICENSE)。本许可不授予分发系统镜像、固件、校准数据或合并二进制的权利。本项目与 Apple、Lenovo、Qualcomm 和 OnePlus 无官方关联。
