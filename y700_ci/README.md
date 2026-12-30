<!-- SPDX-License-Identifier: LicenseRef-MITNC-1.0 -->
# TB322FC 公开源码复验

自动 CI 默认执行 [Linux TM110 部分源码验证](../y700_turnipmetal/v110/ci/README.md)，原有 161 组 Darwin 全量验证仍可通过 workflow_dispatch 的 darwin_full 选项执行。两种覆盖不可互相替代。

从干净的完整 Git 检出运行以下 Darwin 全量计划。使用 Apple Silicon Mac、Xcode 命令行工具、Python 3.12+、Git、Bash、patch、mtools、OpenSSL 和 zstd。输出目录须为仓库外的新目录。建议使用虚拟环境安装[视频测试](../y700_turnipmetal/media_tests/README.md)依赖。已有兼容的 FFmpeg 时，可设置 `IMAGEIO_FFMPEG_EXE` 指向其绝对路径并跳过安装。

```bash
python3 -m pip install --only-binary=:all: --no-deps imageio-ffmpeg==0.6.0
export CPATH="$(brew --prefix openssl)/include"
export LIBRARY_PATH="$(brew --prefix openssl)/lib"
python3 -Bu y700_ci/run.py ../tm03-host-results
```

[工作流](../.github/workflows/tm03-host.yml)只授予仓库读取权限。程序在临时目录按当前提交检出本项目，并按[锁定记录](baseline.toml)检出 v0.15.0 与既有 elden 板级源。优先使用仓库同级的 `turnip-upstream-015`、`chenyuhao0628-legion-y700`，不存在时仅向 GitHub 取对应的公开提交。已有目录缺少固定提交会失败。保留板级补丁摘要验证。可用环境变量 `Y700_ELDEN_SOURCE` 指定已有本地 elden 检出的绝对目录。指定目录缺失时直接报错。CI 从该目录克隆并检出固定提交，测试子进程只读隔离副本。独立构建时冷屏和触控均使用同一检出，HEAD 须为 `7852d821cf7c3cbd8ce0e70f8d89fdf22c5aaf76`。板表、GOP、补丁 02 和 03 按实际消费项核对摘要。历史镜像摘要保持不变。未使用外部 Toolkit 或整套补丁。

1.0.1 的 [TM100 四组测试](tm100.py) 读取 [inputs.toml](../y700_turnipmetal/v100/inputs.toml) 的三个 Git 提交。可分别设置 `Y700_TM100_SYSTEM`、`Y700_TM100_TURNIPMETAL`、`Y700_TM100_MESA` 为已有检出的绝对路径，或把它们放在同级 `tm100-system`、`tm100-turnipmetal`、`tm100-mesa`。没有本地来源时，会向对应的公开仓库获取固定提交。每个输入都在临时目录单独检出。TM100 总回归保留分项日志到报告目录的 `tm100-suites`，另有完整源树校验、七组 macOS 显示回归、上游 DSC 及新旧源码对照。显示报告保存在输出目录的 `display-verification.json`，并由 UniToolKit 验证版本与结构。独立的 [Linux 编译器和 Mesa 后端](../y700_turnipmetal/v100/INTEGRATION_101.md) 另行运行。

GPU 调度对照组还需要 [固定的 0.16.0 与 0.17.0 测试输入](../y700_turnipmetal/scheduler/sources.py)。可将 `Y700_COMPARISON_SOURCE` 指向以 `8ba1bac` 为 HEAD、包含自 `c5dee36` 起完整历史的本地 Git 检出，也可放在同级 `turnip-comparison-017`。未提供本地来源时，测试程序仅在临时目录获取该固定范围。对照组不替换构建使用的 v0.15.0。六个调度模型各自重新生成成套源码。双环、四环及改变提交语义的阶段仅为独立主机模型，未装入系统。

[套件清单](suites.toml)是执行入口。每次重新生成所需板级头文件，分组运行上游原版、仓库检查、02 对照、03 基础版、外设、PowerKit。上游条目在独立空目录中编译并执行，使用 ASan 和 UBSan。已有组合脚本继续按原顺序自行编译并运行模型，按一次集成检查记账，报告中标记为 `integrated`。保留原脚本的 sanitizer 选项，其中 GPU device 模型关闭 leak 检测。Swift、Python 和部分旧版检查不适用双 sanitizer。

TM03 基础版主机检查分为 `tm03.board`、`tm03.media`、`tm03.gpu` 和 `tm03.display`。每组单独核对上游并保留 180 秒时限。视频和温控共享同一份临时生成头。直接运行 `python3 -Bu y700_turnipmetal/lab.py --tm03 --host-only` 仍按原顺序执行全部四组。另有 `ports.bluetooth` 覆盖 I 版 H4 分帧和 UART 停泊，`powerkit.menu` 验证菜单语言回退。

默认核对自 `e43bd75` 起的测试变化。可用 `--base` 指定较新的祖先。受影响项优先执行一次，完整计划仍必须通过。新增测试程序须按路径登记，间接调用的测试列在 `[inputs]`。删除程序、减少断言、移除原有命令或出现跳过记录均阻止自动通过。单独的 [Metal 配对全量复建](../y700_turnipmetal/metal_candidate/README.md) 还需 Mesa 和 LLVM 公开源码，公开计划只含轻量的候选核验。

查看输出目录中的 `report.json` 和同名日志。报告记录实际源码提交、工具链、清单摘要、各项耗时和状态。编译失败的测试不会启动。缺失、超时、跳过、失败、空会话或记录不全均不能通过。测试数以本次执行清单为准，不能从文档或其他项目的套件数推断。

部分上游断言程序成功时没有标准输出。每个独立编译的用例在运行前记录实际可执行文件的 SHA-256，运行并检查原始输出后才在日志末尾追加 `[runner]` 回执。回执中的用例名、摘要和结果须与报告对应。集成脚本仍需自行产生非空输出。

[故障测试](test_gates.py)构造错误源码、失败进程、超时、缺少测试和错配镜像，检查过期稳定字段与证据等级。按公开的 I 版参数和原始分界构造启动头与设备树，经过 02、03 两条路径的实际转换后，分别把基础版和 PowerKit 四档参数送入 Python 构建校验和 Swift OTA 解析器。原 `check.sh`、模块与签名验证继续独立执行。

## UniToolKit 实物复验

`python3 -B y700_ci/test_toolkit_archive.py` 从 Git 当前提交重建纯源码工具包。已有本机生成的四个文件时，把它们所在的目录作为参数。原命令有 `--tag` 时复验也要传入同一标签。验证会比较 ZIP、两份外部校验文件和发布说明，再核对包内每个文件与该提交的源码、许可和 NOTICE，并从独立目录重打包。不同环境的压缩器可能产生不同字节，请在打包环境运行这一检查。

脚本只执行已与该提交逐字节匹配的源码。传感器的两份参考程序仅在临时验证目录提供，因此解压后的测试可执行两项交叉核对。退出失败、缺少参考测试或出现跳过均会阻止发布。采集测试只使用替身。此项不验证设备、引导镜像或安装。

## 早期显示的只读核对

[几何审计](early_framebuffer.py) 使用固定的 FC 板表和 GOP 文件。每次只检查一种材料，文件必须已存在、来源可信且读取期间保持不变。命令在仓库根目录执行。

| 命令 | 能证明的内容 |
|---|---|
| `python3 -B y700_ci/early_framebuffer.py adt "$BOOT_BIN"` | 检查四段长度、唯一的内屏 GOP 路径及 ADT 声明。独立的文件摘要和来源校验仍然必需。 |
| `python3 -B y700_ci/early_framebuffer.py video "$VIDEO_RECORD"` | 只读已单独保存的 48 字节 DarwinBoot Video 字段。不可把完整内存、引导文件或其他数据当作该记录。 |
| `python3 -B y700_ci/early_framebuffer.py console "$CONSOLE_LINE"` | 只读一条已脱敏的 NativeGopDisplay 成功读取控制台的记录，不接收整份日志。 |

三种输入的内屏宽高应为 1904 × 3040，行距 7616 字节，像素深度 32 位。成功仅说明对应输入的几何匹配。早期硬件出光、系统卷挂载和 WindowServer 首帧需要各自的证据。

## 本地第六轮镜像

具备 [I 工作目录和本地依赖](../y700_turnipmetal/README.md#完整离线链接)时，可在同一仓库单独执行以下命令。日志留在本机。

```bash
python3 -Bu y700_ci/readback.py ../turnip-build/TB322FC-TM03-offline-06
```

先按已记录的五份 BOOT.BIN 摘要识别正确的档位，再使用原回读入口核对镜像、内核、Project、传感器与签名，并对这五份文件执行离线 OTA 测试。新构建的 APFS 元数据和哈希可能变化，请使用[对应构建的回读命令](../y700_build/README.md#如何确认重建结果)。公开测试不读取这些文件，不连接平板。主机、离线回读、实机启动与各功能实测分别留证。

## 独立候选与对照

在具备原版 I 和完整离线工具链的 Mac 上使用以下命令。每个目标都需要新目录。基线使用第六轮五份原文件。显示实验保持原触控实现，触控实验保持四档刷新率。选择原 `panel` 策略作为两组触控实验的共同对照。

```bash
lab=y700_turnipmetal/lab.py
out=../turnip-build/TB322FC-TM03-experiments
python3 -Bu "$lab" --tm03 --panel-144 --boot "$out/panel-144/base"
python3 -Bu "$lab" --tm03 --panel-144 --powerkit all --boot "$out/panel-144/PowerKit-05"
python3 -Bu "$lab" --tm03 --touch-gpio-control --powerkit panel --boot "$out/touch-gpio"
python3 -Bu "$lab" --tm03 --touch-dma-burst --powerkit panel --boot "$out/touch-burst"
python3 -Bu y700_ci/readback.py ../turnip-build/TB322FC-TM03-offline-06 --candidates "$out"
```

回读先核对五份基线，再逐份比对七份候选的启动参数和传感器包，按构建开关核对两处内屏时序表、触控标记及 138 个原模块。两组分别执行本地 OTA 测试。末行 JSON 分开列出两组摘要。候选的摘要仅记录本次构建，不能替换基线。去掉各自实验开关即可重建默认配置。

| 范围 | 主机或离线检查 | 同机验收需补充的数据 |
| --- | --- | --- |
| [内屏](../y700_turnipmetal/PANEL-144.md) | 五档切换、双路失步、故障回滚、睡醒时序、双屏带宽 | 实际双路刷新率、欠载、掉帧、接坞、短睡和长睡后的档位与功耗 |
| [触控](../y700_touch_dma/README.md) | GPIO、原 DMA、分块 DMA 的固件和路由，超时及取消回退 | 冷启动、固件重载和首触延迟，连续滑动、笔、键盘、旋转与 IRQ 错误 |
| [视频](../y700_turnipmetal/media_tests/README.md) | 4K Main10 开放 GOP 反复跳转、逐帧摘要、编码前等待和 UBWC 读回 | 硬解路径、花屏、丢帧、录屏停止与截图翻帧竞争 |
| [UFS 投递](../y700_perf/ufs_delivery/README.md) | 临时队列副本、回调重入和多线程投递 | [只读文件 Q1/Q16](../y700_perf/ufs_read/README.md) 的 IOPS、p95/p99、CPU、错误、寿命与休眠恢复 |
| [Wi-Fi](../y700_perf/wifi/README.md) | 比较 TX 分段帧复制、过滤、队列背压和所有权 | 固定 AP、信道和距离，比较上下行吞吐、丢包、重传、CPU 与能耗 |
| [功耗](../y700_perf/build.sh) | 在临时目录构建并测试原 V2/P1，覆盖温控、外部供电、传感器缺失、空闲与休眠回退 | 交互、持续 CPU/GPU、桌面空闲、息屏的频率驻留、温升、能耗和唤醒时间 |

UFS 投递与 Wi-Fi 只在临时主机副本中运行。没有修改 WriteBooster、频率上限、温控阈值、深睡策略或固件充电保护。主机测试不安装或启动性能服务。

实机记录应包含设备、源码提交、镜像摘要、策略、供电、起始温度、亮度、显示档位、接坞状态和负载。一次只改一项，交替测 A/B/B/A，保留错误及每轮数据。确认同机结果前保持原默认值。

DP、USB、音频、充电和 OTA 沿用本仓库实现及原故障测试。按[外设验收](../y700_peripherals/PACKAGE.md#外设验收)分别核对双口切换、外屏模式与音频续播、USB 并发及拔插恢复。再按[电源策略](../y700_powerkit/README.md)核对供电变化、温控保护和睡醒，单独保留升级回退记录。主机测试与文件回读不写入 ESP 或设备。

## 来源

测试组织参考 [Legion ea8fc7f](https://github.com/chenyuhao0628/legion-y700-gen4-macos/commit/ea8fc7f7f26f92e9675e813bb4f8d2db271a5e48)。本仓库直接调用固定提交的 `tests/host-tests.toml` 和已有 overlay，未复制其运行脚本。上游与板级源沿用各文件原许可，参见 [NOTICE](../NOTICE)。
