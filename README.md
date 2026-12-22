# macOS on Lenovo Legion Y700 Gen 4

联想拯救者 Y700 第四代（**TB322FU / elden / Snapdragon 8 Elite**）的实验性 macOS 移植。这里发布板级适配、驱动构建脚本、独立横屏键盘和实机测试数据。测试基线为上游 v0.14.0。

**特别感谢 GitHub 项目 [yzddmr6/onepluspad-2-pro-macos](https://github.com/yzddmr6/onepluspad-2pro-macos) 及所有贡献者。** 本项目基于其原生 macOS 移植工作，沿用启动链、驱动框架、构建工具与测试方法。[上游源码版本](https://github.com/yzddmr6/onepluspad-2pro-macos/tree/190aa67ffd3069f0e4b33e0123f2e9b8c246e615) · [版权与来源](NOTICE) · [许可证](LICENSE)

> **仅发布源码。** 仓库没有 macOS 镜像、原厂固件、签名私钥、分区备份或可直接刷入的安装包。只在 TB322FU 上进行过实机验证。请勿把一加平板的安装器、分区地址或其他设备的刷机 XML 用在 Y700 上。

## 实机进展

| 功能 | 在测试机上的表现 | 实现 |
| --- | --- | --- |
| 显示 | 1904 × 3040 原生面板，横屏 270°，2 倍缩放，物理刷新约 120 Hz。硬件同步翻页后，手动拖窗未再观察到撕裂 | [显示适配](y700_display/) |
| 触摸 | 统一按下和移动的坐标换算，修正物理尺寸。重复点击和拖动通过实测 | [触控适配](patch_y700_touch.py) · [坐标验证](analysis_y700/verify_touch.py) |
| 双 USB-C | 两个接口分别接键鼠均可用。两口共用控制器，长边连电脑调试时先拔下数据线再测试外设 | [角色切换](y700_dual/) |
| 背光 | 可从系统调节亮度，滑块最低档仍可见，关屏独立处理 | [AW99706A](y700_av/backlight.cpp) |
| 内置扬声器 | 两颗 AW88461，经第二路 MI2S 的 SD1 播放 48 kHz 双声道。保留额外衰减，未启用麦克风 | [音频适配](y700_av/) |
| 实体音量键 | 修正音量加减反向，保留电源键与去抖逻辑 | [按键映射](y700_input/build_input.py) |
| 横屏键盘 | Y700 Keyboard 1.3.1 支持简体拼音和 ABC，处理重新聚焦后才能组词的问题，菜单栏仅显示键盘图标 | [源码与使用说明](Y700Keyboard/) |

## 拖窗帧率

相同的 AppKit 窗口移动测试中，更新前测得 **43.0 FPS**，启用硬件垂直同步和翻页后三轮平均 **109.3 FPS**。三轮记录到的 1,332 帧均由显示控制器翻页，未回退到 CPU 复制。

| 更新前 | 第 1 轮 | 第 2 轮 | 第 3 轮 |
| ---: | ---: | ---: | ---: |
| 43.0 FPS | 103.2 FPS | 110.1 FPS | 114.6 FPS |

面板扫描频率和应用交付新帧的速率是两项不同的指标。结果来自单台设备的短时测试，不能保证每个应用持续达到 120 FPS。[测试方法、原始数据与限制](y700_display/README.md)

## 从哪里开始

- **只想使用横屏键盘**，可单独构建 [Y700 Keyboard](Y700Keyboard/README.md)，不需要重建系统。
- **检查代码**，在 Linux 或 WSL 安装 Python 3.11+、Clang、GCC 和 G++，运行 `bash check.sh`。这组测试无需连接平板。
- **研究完整移植**，先读 [构建说明](BUILD.md)。板级差异在 [板级配置](y700-macos/boards/erhai/)，最新驱动组合入口是 [build_input.py](y700_input/build_input.py)。保留的 `erhai` 路径和名称来自上游。
- **查看原始工程**，[y700-macos/](y700-macos/) 目录保留上游源码和本地适配。该目录中的安装说明针对原机型。

## 限制与调试环境

- 当前为开发版本。测试配置开启了 USB 调试 Shell 和 HID 输入，连接的电脑可控制设备。只连接可信电脑，勿在这类测试配置上处理敏感数据。
- 已测试原生尺寸的横屏显示。其他缩放模式可能回退到复制显示。保留原有背光处理，关闭了原机型的深度断电重建流程，未完整验证长时间休眠和唤醒。
- 不同版本、容量和分区布局可能不兼容。测试结果只覆盖上表项目。刷写前请单独备份自己的设备，并确认有可用的恢复路径。

## 致谢与许可

上游仓库的实际地址是 [yzddmr6/onepluspad-2pro-macos](https://github.com/yzddmr6/onepluspad-2pro-macos)。感谢 yzddmr6、上游贡献者及 [NOTICE](NOTICE) 中列出的相关项目。Y700 适配由本仓库独立维护。

保留上游版权、许可证和来源记录。各文件采用其标明的 SPDX 许可证，第三方条款见 [LICENSES](y700-macos/LICENSES/)。上游文档中提到的原厂固件未随本仓库发布。独立键盘使用 [MIT 许可证](Y700Keyboard/LICENSE)。本项目与 Apple、Lenovo、Qualcomm 和 OnePlus 无官方关联。
