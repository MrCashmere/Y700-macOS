<!-- SPDX-License-Identifier: BSD-2-Clause-Patent -->
# TB322FC 触控 SE-DMA 离线候选

沿用 Y700 的 NT36536、原触控固件、笔端点、软键盘和屏幕旋转服务。[TurnipMetal 实验入口](../y700_turnipmetal/lab.py) 的 `--ports` 只试链接，[PowerKit 05](../y700_powerkit/README.md) 也会在 E、I 校验后将两份重编对象装入临时树。缺省保持 GPIO，只有 `elden-touch-dma=1` 时才尝试 SE4 DMA。以下候选未在平板上验证。

## TM03 固件传输对照

固定同一台 TB322FC、同一份 I 输入、同档 `--tm03 --powerkit panel`，按表中三种方式分别生成和回读。需要全功能策略时另做一组 `full`，不要把 safe 和 panel 当成同一策略。实验开关互斥，不能和 `--panel-144` 同用。普通四档和 02 不接受触控实验的标记。回读时必须重用构建时的开关。

| 附加编译选项 | 固件 SRAM 写入 | 运行时辨别 |
| --- | --- | --- |
| `--touch-gpio-control` | GPIO，1 KiB | 保留原档参数，驱动跳过 DMA 初始化，发布 `Y700TouchGpioControl=true` |
| 无 | 原 SE4 DMA，1 KiB | `TouchSpiMode=geni-se4-dma`，没有实验标记 |
| `--touch-dma-burst` | SE4 DMA，最多 4 KiB | `Y700TouchDmaBurstBytes=4096`，回退后为 0 |

只有第三组改变 SRAM 分块。[传输逻辑](DmaLifecycle.inc) 在 4 KiB 边界和每段末尾截断，逐块重选页。将地址头计入后，最大 4,097 字节，小于原来的 16 KiB DMA 缓冲。四段的地址、源偏移、CRC、时钟、缓存处理、固件校验、触点读取、IRQ、笔与键盘路由不变。选页或数据失败后中止整轮，在既有停机和映射保留逻辑后，走一次从控制器复位开始的 GPIO 完整重载。若请求休眠或停止，则取消后续写入和重试。

```bash
python3 -B y700_touch_dma/candidate.py --touch-gpio-control
python3 -B y700_touch_dma/candidate.py
python3 -B y700_touch_dma/candidate.py --touch-dma-burst
```

三条命令都可加 `--kernel` 复核 arm64e 对象。[固件模型](test_firmware.cpp) 将合成字节交给临时树的 `download()`、SPI 写入及 GENI 传输函数，按设备端协议重组并核对 218,860 字节。单次成功加载的 SRAM 写块从 217 个降到 56 个，含选页的命令从 434 条降到 112 条，仅计 SRAM 阶段。逐一注入 112 个传输故障、224 个休眠或停机请求，另测两轮均未收到 SRAM 确认时拒绝加载。控制器能否接受长写、实际耗时和功耗仍待实测。

按 GPIO、原 DMA、分块 DMA 的顺序比较。每次记录编译提交、启动镜像摘要、策略、刷新率、供电、温度、`TouchSpiMode`、`TouchDmaFails` 和 `TouchDmaPinned`。回退会话单列。分别记录总线读 P50/P95、固件重载、首个可用触点和触控到画面的时间，均值和最大值不能代替分位数。日志中的固件计时从既有 500 ms 等待后起算，不含后续笔扫描设置。复核快速连点、拖动、多指、笔、横屏键盘、镜像、接坞及睡醒。异常时退回同档无实验开关的已核验版本。

## 离线复验

在本仓库的同级目录放置 `chenyuhao0628-legion-y700`，或以 `Y700_ELDEN_SOURCE` 指定已有检出的绝对目录，版本固定为 [7852d821](https://github.com/chenyuhao0628/legion-y700-gen4-macos/commit/7852d821cf7c3cbd8ce0e70f8d89fdf22c5aaf76)。使用 Python 3.11+ 和 C++17，在本仓库根目录执行以下命令。已按本地构建指南准备同级 `bin` 工具目录时，先执行 `export PATH="$PWD/../bin:$PATH"`。

```bash
python3 -B y700_touch_dma/candidate.py
# Apple Silicon、macOS SDK、llvm-nm、llvm-objdump 和 otool
python3 -B y700_touch_dma/candidate.py --kernel
# 已具备完整 I 版及 TurnipMetal 构建输入时
python3 -B -u y700_turnipmetal/lab.py --ports
```

- 第一条运行十个 ASan/UBSan 模型，覆盖 GENI、SE-DMA/SMMU、唤醒、DMA 停止与回退、源码路由、[屏幕初始化](test_start.cpp)、[报告协议](test_report.c)、整帧处理和固件传输。路由模型使用缩小且重排字段的控制器，检查 12/16 位报文、横屏键盘各模式、镜像四向直触、笔优先、边界和触点取消。[整帧回放](test_frames.cpp) 直接编译临时树中的 `report()`、`processContacts()`、`serviceStep()`、`pollTick()`、`waitWorker()` 和取消逻辑，模拟 SPI、IRQ、固件加载与 HID 接收端。覆盖真笔与横屏键盘交接、校验失败、四向镜像切换和 32 轮恢复、休眠及唤醒重试。
- 第二条还会从源码编译 `Nt36536.o` 和基础 `Y700Native.o`，核对双向调用、arm64e、静态栈、SHA-256 导入、固件路径和 8 组 HID 物理尺寸。公开 SDK 缺少的 XNU 声明见 [Kernel.h](Kernel.h)，签名参照 [XNU sha2.h](https://github.com/apple-oss-distributions/xnu/blob/main/libkern/libkern/crypto/sha2.h)。
- 第三条改用 I 版已注入霍尔、触觉和接坞统计的 `Touch.cpp` 重编。对比两个原对象的导出符号和认证重定位，额外允许 [Route.h](Route.h) 声明的五个类型安全的接口。保留 GPU 和温控依赖，加入 `ARMPlatformStandIn` 提供的共享 SMMU 锁。原有 E、I 及发布路径不变。

## 适配边界

[core.patch](core.patch) 保留本地权限检查、GPIO 读写逻辑、触控芯片识别、固件校验与休眠后重新加载。使用本地 `nt36536-xn242.bin` 的原路径和填零到 258048 字节后的摘要，SRAM 分段和 CRC 对应本地 [原固件适配](../patch_y700_touch.py)。[Route.inc](Route.inc) 通过实际成员读取笔设备及在场状态，逐字段转换触点。恢复、睡眠和卸载均从统一取消入口释放指针。GPIO 速度上限采用上游板级设定 10 MHz，DMA 目标为 9.6 MHz。配置时使能两路 DMA 中断位。传输按方向清除完成标记，双向操作在两路均完成后复核迟到错误。保留有序寄存器写和原有缓存屏障，不启用供体的快速时钟或 15 KiB 固件分块。未接入对方独立虚拟键盘、探测模式、手写笔协议或 FIFO 运行路径。

DMA 仅映射专用收发区，睡眠前停止传输，唤醒时检查并按需重建映射。若重映射失败并要求保留缓冲区，已启用的 SE4 仍须停机。复位前清除旧中断，收发两路均须返回新的复位完成标志。[配置和传输错误回放](test_transport.cpp)检查首次复位结果。无法确认停机时保留缓冲区，回退和卸载不再重复复位，撤销休眠也不重新绑定 DMA。配置前复位成功且已重新编程时，停止仍须重新确认。读触点中途切换至 GPIO 时，丢弃重读帧，释放笔并取消触点，再由唤醒状态机重载固件。

键盘模式 4–7 与真笔共用 HID 报告 ID 1。真笔进入感应区时先更新路由状态，再释放旧的模拟笔，最后提交真笔报告。GPIO 触控帧校验失败时立即释放笔并取消触点，避免最后一次抬手丢失后一直按下。候选内部的 `y7_contacts` 传递按下、移动和异常记录的触点掩码，`y7_cancel` 传递丢帧标志，必须整对重编，不能混用旧对象。

### 控制器恢复和屏幕初始化

[报告头判定](Nt36536Report.h) 在触控校验前识别看门狗复位。连续四个完整报告的前六个字节各为 `0xfd` 或 `0xfe` 时，释放笔并取消触点，交给原唤醒状态机重载。普通报告、完整取消、睡眠和重载会清零计数。原六个 `0x77` 仍立即恢复。DMA 校验错误仍在首个坏帧回退 GPIO。笔尾单独校验失败保留当前笔划，未增加失笔超时。

屏幕报告缓冲、锁或 HID 事件服务首发通知不可用时，驱动拒绝启动。显示 UUID 晚到仍沿用原有延迟发布。主机模型只模拟资源失败和控制器报告，实机是否出现相同看门狗报文尚待验证。

### 坏帧后的同 ID 复用

原 [Nt36536.cpp](../y700-macos/drivers/board/erhai/touch/Nt36536.cpp) 只把每个 6 字节槽首字节低 3 位的状态 1 和 2 识别为在场。本地没有 TB322FC 的原始抓帧可确认二者切换规律。[报文解码](Packet.h) 和离线回放按 1 为 DOWN、2 为 MOVE、3 为 UP 建模。UP 与该 ID 缺席一样结束接触。12 位和 16 位坐标共用以下规则。

- GPIO 坏帧前的最后一帧为 MOVE，随后首个通过校验的同 ID 为 DOWN，且两帧该 ID 各只有一个合法槽，允许重新走当前键盘、镜像或直触路由。重复坏帧不会生成事件。
- DOWN → 坏帧 → DOWN 无法区分短点按复用与持续按住。此时以及旧 ID 继续 MOVE、槽位冲突时，保留抑制。已经取消的 ID 如果出现坐标越界、保留事件或与 UP 冲突的槽位，仍视为没有确认离开。其他 ID 可独立操作。短点按仍有漏报可能，不能用延时或坐标距离推断新按下。
- 对因坏帧被抑制的 ID，后续单独的 MOVE 不产生按下。只有再遇到一次独立的 MOVE → 坏帧 → DOWN，才可重新进入上述判定。此前因切换镜像或触碰黑边而被屏蔽的 ID 仍需先离开。
- 睡眠、控制器重载和完整取消清空上述记录。没有证据证明无 IRQ 时重复读取事件页不会取走下一帧，因此不增加 GPIO 读写。

[整帧回放](test_frames.cpp) 覆盖键盘 0–8 模式、有效 UP 后无空帧复用、同帧多 ID、持续按住、重复槽位、镜像切换和真笔接管。实机还需确认 MOVE → DOWN 是否只出现在新触点，若控制器长按时也在两种状态间跳变，仍可能把续按识别为新按下。

### 连续点按和多指交接

[整帧回放](test_frames.cpp) 让同一 ID 在同一位置连续按下和抬起，两个动作之间没有空帧。每种组合回放 64 次，覆盖 12/16 位坐标、65/120 字节读取、8 种键盘模式、普通直触以及 4 个方向各 2 种镜像模式，共 4,352 次。每次读帧后才模拟下一个中断。逐次核对每批最多 8 帧、键盘按下和抬起次数、原生触点计数以及最后的中断使能状态。这项测试没有测量实机采样率。

原生 HID 有 8 个触点槽。旧手指离开时需先发送抬手报告，该槽到下一份报告才可复用。原有逻辑在 8 槽占满且同帧换指时会漏掉只持续一帧的新按下。[候选核心](core.patch) 仅在有手指离开且新旧 ID 合计超过槽位数时，先报告真实抬手和存续手指，再用本次读到的触点报告新的按下。两种坐标格式分别在直触和镜像下检查 32 次换指，核对坐标、槽号和报告顺序。真正同时在场的第 9 个触点仍超出描述符容量。

### 中断合并与等待窗口

[共享 TLMM 处理程序](../y700-macos/drivers/common/irq/Sm8750Irq.h) 在 SPI 208 上检查 GPIO162，屏蔽输出并递增唤醒计数。原始边沿在屏蔽期间仍可锁存。[触控线程](../y700-macos/drivers/board/erhai/touch/Nt36536.cpp) 负责清锁存、读取 SPI 和重新使能。触控没有使用 `IOInterruptEventSource`。中断初始化失败时仍用原定时器轮询。

[等待窗口回放](test_irq.inc) 直接编译候选线程的等待逻辑，用单个锁存位、唤醒计数和模拟的 XNU 等待函数控制事件先后。旧逻辑要求中断已使能才检查锁存，可能在线程准备休眠时忽略已屏蔽的有效事件。模拟连续 5 次按下和抬起，第 9 帧 DOWN 到达时本轮已处理 8 帧。若等待 2 毫秒期间 UP 覆盖了 DOWN，旧逻辑只投递 4 次。

- 现在登记等待前后都检查原始锁存。每轮仍最多读取 8 帧，有待处理的边沿时允许立即继续一轮。若两轮都达到上限且仍有积压，恢复原 2 毫秒让步。测试覆盖连续 34 帧，也在两种坐标格式、两种读取长度及键盘、直触、镜像下分别复验上述第 9 帧场景。
- 正常空闲仍等待 60 秒。检测到中断未重新使能时使用已有的 20 毫秒回退周期，若在登记等待时失能，则撤销这次长等待。只有唤醒计数变化、没有锁存时不读 SPI。
- 中途收到睡眠或停止请求时不再继续排空余下帧。固件恢复仍保留原来的让步及加载失败后 1,500 毫秒重试间隔。

[GPIO 中断状态](../y700-macos/drivers/common/tlmm/Sm8750TlmmIrq.h) 只有一个锁存位。若 DOWN 和 UP 在清锁存或首次读取前已经合并，且控制器只保留 UP，就不能可靠还原点击。候选不会从孤立 UP 补发 DOWN，也不假定芯片有帧队列。持续饱和让步及备用定时器轮询期间仍可能发生覆盖。实机还需检查控制器是否缓存多帧、中断合并频率和工作线程调度延时。

模型无法证明实际引脚、时钟、总线、内核私有 ABI、休眠恢复或交互延迟。上机前仍需逐项验证固件加载、DMA 错误回退、长按中断、接坞旋转和多次睡眠唤醒。旧版按固定机器码偏移工作的 [verify_touch.py](../analysis_y700/verify_touch.py) 仍供原版打包使用，不能用于签发本候选。

## 来源

[03-touch-pen-vkbd.patch](https://github.com/chenyuhao0628/legion-y700-gen4-macos/blob/7852d821cf7c3cbd8ce0e70f8d89fdf22c5aaf76/patches/v0.15.0-elden/03-touch-pen-vkbd.patch) 提供两份传输头、两组模型和传输实现，版权归 2026 chenyuhao0628、yzddMr6 及贡献者，适用 [BSD-2-Clause-Patent](../LICENSES/legion-y700-gen4-macos.txt)。[candidate.py](candidate.py) 固定补丁摘要并在临时目录提取所需部分。原触控和路由代码保留原有[触控许可](../y700-macos/drivers/board/erhai/touch/LICENSE)和逐文件许可。
