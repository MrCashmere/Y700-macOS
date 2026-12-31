# TurnipMetal 1.2 四模块集成，本机隔离回归

正式非强制推送的精确源码提交：[30c35e527a6e0ed37d41b637155e9c17ce5cd70a](https://github.com/MrCashmere/Y700-macOS/commit/30c35e527a6e0ed37d41b637155e9c17ce5cd70a)，Git tree **2c5a3513c50d20eacc6213c81e12ca71e2608a61** 与早先本机实际测试提交 659346a84833aabadbbc83308db54713be78c7a5 逐文件完全相同（Git commit 元数据不同）。用户明确同意恢复推送后，只更新独立 1.2 integration，保留三专项独立证据父链。正式三个 GitHub Actions 均 success，下载官方四个归档独立核验了500份逐轮日志、旧24门、四模块源码/行为收据及开启的 hosted LSan。此前历史证据仍字节不改，不修改 main。

本机恢复检查点：相对 4ab91a8 的51个路径代码/测试/文档及CI差异，gzip 82,616 B、SHA256 424bb59a36405eeccfdcda9bb59b47c48327d79426b5bb472d6a59cd99d1b034；从另一份干净4ab91a8工作树实际应用，重建的 Git tree 与 2c5a3513c 完全相同，无需任何真实设备、密钥、安装包或私有固件。

## 四专项完成的确切范围

### Bluetooth

作为正式1.2 source stage 的 fc-radio 子树，保留 FC1.1 的全32文件锁定。修改实际 HCI shim，不替换 OnePlus 板级电气、SCO路由、LE connection-update mask、scan credit、H4/park 及现有电源实现。关键是仅实际送出 global LE Set Random Address 后增加待答；CC成功确认、CC/CS失败回收、CS成功不提前回收；关闭旧TTY时真实缓冲答复仍更新 controller 状态；未送出的 HCI Reset 不把在用地址搞丢。独立217场景、7722断言；旧实际 FC 错误890个断言/84场景，新0。四份单独故意撤销修正的负控依次产生840、790、70、50不符（不是额外真实bug或计数），所有16门即11正向通过、5预期拒绝。保留198直接扫描、8 worker 和 HCI/ATT/MTU/H4/UART/NVM/sleep/bringup。

原有 bringup 假板测试实际超时120秒；用不改断言的旧源码阶段输出复现卡在testLevels。每个新 fake Board 创建时归零独立夹具的共享Bringup对象，19处只修改测试夹具生命周期，同一Board内连续操作、休眠和所有既有断言未删。完整九项最终均通过。此为测试设施问题，不声称真实设备供电问题修复。

### Gunyah

[独立来源和证据312477c](https://github.com/MrCashmere/Y700-macOS/tree/312477c388b9efe02cec25125ca7918ec6ee7515/y700_turnipmetal/v120/virt)。在真实 FC 启动源覆盖层与S120虚拟化源上保留资源描述转交、来宾内存预算、资源所有权/回收合同；主机35/35，独立主题源码锁定补丁8/8（libkrun 5、EDK2 3）。本次同树主机重跑通过，当前获准 guest 内存仍为0，不启动任何真实来宾。无法验证实机RM、目标授权、宿主物理内存和guest执行。

### 物理GPU

[独立来源和证据dd5dda6](https://github.com/MrCashmere/Y700-macOS/tree/dd5dda67a686b0644e1419b38381cbd720855469/y700_turnipmetal/v120/gpu_target)。在实际 A830/G120 源及host mock上执行7个 host 翻译单元、5个 arm64e 交叉编译未链接对象、160种预算用例（旧策略147差异、候选0）、49种呈现分类、32种 backend ABI 配对（1接受、31拒绝）；真实 NativeAdrenoRing 的18个host轨迹及6038次合成成功提交，不访问真实寄存器。实际 target 入口在所需FC板级校准/授权固件、Apple目标环境和物理GPU未验时返回3（不创建输出）。真实GPU执行、present确认和实际scanout仍缺独立证据，不能由host提交或通知推断。默认FC8、1536MiB、目标激活BLOCKED。

### 外屏HiDPI

[独立来源和证据044f683](https://github.com/MrCashmere/Y700-macOS/tree/044f683475afe134a1592355801b244f8228497b/y700_turnipmetal/v120/hidpi)。真实 FC DP/GOP 生成源保留训练可行的原始EDID首选时序、只读首选RPC、活动代数/失连失效，不把恢复1080p冒充显示器原生模式。17类离屏运行、15,667,200个独立像素逐点一致、15类实际路由及四类DP热插拔状态；同一不支持的scaled UBWC帧在1000次尝试机会下旧重试1000次、新只尝试1次。既有Fence等待、transient失败、新帧替换控制仍通过。真实WindowServer HiDPI菜单不发布，FC8缩放输出转换、私有槽退休、物理hotplug/latch/扫描输出未确认。无需或未经授权修改设备。

## 验证边界与进度记录

- 精确本地四模块收据全部经共同 source-tree/各log hash 核对器实际通过。ASan/UBSan在本机启用；本地LSan实际报ptrace不支持，明确记为NOT RUN，不代替正式hosted LSan。
- R1–R510在本地综合树逐项实际复跑通过，既有Linux门21正向+3必须拒绝通过，Apple CF/IOKit未执行。UniToolKit本机60/60。
- 综合轻量stage第一次发现旧v100/radio.py与新子模块名冲突，按明确文件路径绑定修正后实际导出66 Mesa补丁、FC Bluetooth候选67文件、FC video108文件。源级，不是目标构建。
- 首次综合500前因partial clone少了初版DP控制的真实公开blob 52d7ac9…严格停止；未计通过。只读取固定公开对象、核对 Git object ID、补齐本地对象后另用空目录执行同一500入口。旧的失败日志保留。
- 这次没有合main、Release、连接或刷写任何真实设备，不上传系统镜像或安装包。

## 最终本机 1,010 项再复核

同一精确树的 R511–R1010 **500/500** 已由完整入口从零构建后正常完成（229原生+271 LLVM/AIR软件 Vulkan）；500条编号、名称、状态、原日志 SHA 逐项验证，与 R1–R510 的510项独立主机回放分列，总计历史序列1010通过。本地新500收据 SHA256 2197c28522a919d476d8439ae02e622a879db9d2935d11add6f1a3835e821ce9，旧510收据 acb369f67206b23daeafb93f9fdc3f6d8c25807a0b40d1cb36ccba189d331b59，四专项共同收据 fe0db3c0d72ce9db482f2597c18df2243bf3ec0bedf695841b9512c270fac93a。

源内此前收据仍属于已经验证的309dd83；本机这次的659346a与正式源码30c35e5树相同；本机 LSan 仍不可用，不以它代替正式30c35e5的 hosted LSan。

## 后续实机验收设计（未执行）

以下是物理目标日后在明确授权下的验收条件，不是本轮软件模拟的结果，也不要求现在连接任何设备。

- **BLE 输入/唤醒：** [同板仓 #50](https://github.com/chenyuhao0628/legion-y700-gen4-macos/issues/50) 曾报告 LE 计数从39变为40、输入却未恢复。这种链路活动不能代替真实鼠标输入。使用已绑定的 BLE 鼠标，分别验证长时间静置后和整机睡醒后的指针移动及按钮事件，确认两条路径真实响应；以 Classic Bluetooth HID 作独立对照，明确区分已连接、收到数据、真实HID事件及应用可见输入。RF、固件、Apple目标蓝牙驱动/实机电源状态尚未验收。
- **外屏 HiDPI：** 分开记录 AppKit 报告的逻辑 points/窗口尺寸、backingScaleFactor 与实际 backing 像素尺寸、DP 链路物理宽高及刷新 Hz（并确认真实输出）。同一显示器的不同逻辑模式不要被误作重新训练的物理模式；仅逻辑/背板或驱动回调通过均不能证明物理呈现成功。覆盖拔插、不同EDID、热重连后的菜单代数、槽引用/退休及锁存确认；这不改变默认物理路径关闭。
- **Gunyah/容器：** 先在独立的、已获准的实机目标上证明真正 ARM64 Linux guest 能启动、退出、回收，以及 Docker 工作正常，并核对选定容器镜像的精确 OCI manifest digest 和 ARM64 平台架构。然后才可用三台 FRR 路由节点在独立虚拟网络建 OSPF 邻接及学习路由，验证远端 LAN ping。网络功能成功也不等于 Huawei eNSP/VRP 兼容、x86 客体虚拟化或 nested VM 可用；与真实目标缺件和当前获准 guest 容量为0 的状态严格分开。此处不运行该拓扑或镜像。


## 正式 GitHub Actions 全绿与独立归档核验

| 正式工作流（精确30c35e5） | 观测结果 | 官方原始归档 |
| --- | --- | --- |
| [FC Bluetooth](https://github.com/MrCashmere/Y700-macOS/actions/runs/52931795585) | **11正向+5预期拒绝**；217实际场景、7722断言，旧890→新0；32份原始日志独立核验，ASan/UBSan/LSan启用。 | [18314744284](https://github.com/MrCashmere/Y700-macOS/actions/runs/52931795585/artifacts/18314744284) / 11,475 B |
| [旧Linux、UniToolKit和HiDPI](https://github.com/MrCashmere/Y700-macOS/actions/runs/52931795524) | 21正向+3预期拒绝，单列1个Apple CF/IOKit框架BLOCKED；60/60 UniToolKit；HiDPI 11个日志的15,667,200像素+17场景/15路由及真实生成源码控制通过。旧门未关闭LSan，HiDPI hosted LSan开启。 | [18316770504](https://github.com/MrCashmere/Y700-macOS/actions/runs/52931795524/artifacts/18316770504) / 6,597,677 B；[18315309011](https://github.com/MrCashmere/Y700-macOS/actions/runs/52931795524/artifacts/18315309011) / 4,491 B |
| [Gunyah/GPU与R511–R1010](https://github.com/MrCashmere/Y700-macOS/actions/runs/52931795542) | **500/500**（229原生 ASan/UBSan/LSan + 271实际 LLVM/Mesa AIR 软件GPU）；35/35 Gunyah host，guest授权额度0；GPU 7 host 翻译单元、5个 arm64e未链接叶，18环轨迹/6038合成提交，真实物理target仍BLOCKED。 | [18316456315](https://github.com/MrCashmere/Y700-macOS/actions/runs/52931795542/artifacts/18316456315) / 198,959 B |

四个官方ZIP的 SHA256：

- Bluetooth：fe584df7117dd8cee7bdd215dd69913cde7ad721389cdecdb13daad266c88821
- 旧Linux：32f2094d70a595934ef25bf39f5d4e7f4821b22b205b4b4eaa2e8e991838a53d
- HiDPI：f5abd93e6b5288882a14715d4a150720cd7a78df8497402ed8a17997eb8e0ae8
- 500 + GPU + Gunyah：49fca0ed41c02396dd37d339cda53ffbd43ade57bc815598ca108ed8f6d81917

独立归档总收据 SHA256：ad4ea2c178350a7bc5e9ee5a4680e5aa6dcd3913c310c642e5e42cdce94905e8（原始本机核验JSON，所有结论和记录也收入本目录综合收据）。UniToolKit正式日志 Ran 60 tests in 9.202s 紧接 OK。旧框架阻塞不算成功，完整历史161组Darwin套件仍未执行。本地历史510项实际复跑绑定与30c35e5相同的源树；新正式500也完整复跑；不能把旧历史510称为新的hosted510。各模块实际执行的普通、原生模型与软件GPU符合性不与物理Adreno、目标KEXT、Apple框架或授权系统启动等同。

本目录保留 [综合收据](HOSTED_AND_LOCAL.json)、[500完整逐项收据](hosted-500-receipts.json.gz)、[四模块完整收据](hosted-four-modules-receipts.json.gz)、[旧24门完整收据](hosted-legacy-receipt.json.gz)、[历史510本地逐项清单](local-history-1-510.json.gz) 以及 [精确归档核对器](verify-hosted-artifacts.py)。压缩JSON中标记 json_exact_utf8 的文本保留原始ZIP中JSON的完整UTF-8字节，可重新计算每个记录的SHA。正式归档下载后，可给核对器提供 --core/--radio/--hidpi/--legacy 四个ZIP、--repo 完整本仓、--out 全新目录及测试 commit/tree；不会解包或部署系统镜像。证据提交仅新增本目录，不修改已经测试的源码。所有物理设备、Apple目标、guest实际运行仍未验证，不创建Release、不连接/刷写设备。
