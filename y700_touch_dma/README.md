<!-- SPDX-License-Identifier: BSD-2-Clause-Patent -->
# TB322FC 触控 SE-DMA 离线候选

沿用 Y700 的 NT36536、原触控固件、笔端点、软键盘和屏幕旋转服务。只有 [TurnipMetal 实验入口](../y700_turnipmetal/lab.py) 的 `--ports` 会在 E、I 校验后将两份重编对象装入临时树。该入口只试链接，不生成可刷写包。候选代码仅在 `elden-touch-dma=1` 时尝试 SE4 DMA，缺省保持 GPIO。实验未在平板上启用该参数。

## 离线复验

在本仓库的同级目录放置 `chenyuhao0628-legion-y700`，版本固定为 [0c58a093](https://github.com/chenyuhao0628/legion-y700-gen4-macos/commit/0c58a093b16317806a316ee00e1ce1d38c12a14b)。使用 Python 3.11+ 和 C++17，在本仓库根目录执行以下命令。已按本地构建指南准备同级 `bin` 工具目录时，先执行 `export PATH="$PWD/../bin:$PATH"`。

```bash
python3 -B y700_touch_dma/candidate.py
# Apple Silicon、macOS SDK、llvm-nm、llvm-objdump 和 otool
python3 -B y700_touch_dma/candidate.py --kernel
# 已具备完整 I 版及 TurnipMetal 构建输入时
python3 -B -u y700_turnipmetal/lab.py --ports
```

- 第一条运行 GENI、SE-DMA/SMMU、唤醒、DMA 停止与回退、源码路由及完整帧处理六个 ASan/UBSan 模型。路由模型使用缩小且重排字段的控制器，检查 12/16 位报文、横屏键盘各模式、镜像四向直触、笔优先、边界和触点取消。[整帧回放](test_frames.cpp) 直接编译临时树中的 `report()`、`processContacts()`、`serviceStep()` 和取消逻辑，模拟 SPI、IRQ、固件加载与 HID 接收端。覆盖真笔与横屏键盘交接、校验失败、四向镜像切换和 32 轮恢复、休眠及唤醒重试。
- 第二条还会从源码编译 `Nt36536.o` 和基础 `Y700Native.o`，核对双向调用、arm64e、静态栈、SHA-256 导入、固件路径和 8 组 HID 物理尺寸。公开 SDK 缺少的 XNU 声明见 [Kernel.h](Kernel.h)，签名参照 [XNU sha2.h](https://github.com/apple-oss-distributions/xnu/blob/main/libkern/libkern/crypto/sha2.h)。
- 第三条改用 I 版已注入霍尔、触觉和接坞统计的 `Touch.cpp` 重编。对比两个原对象的导出符号和认证重定位，额外允许 [Route.h](Route.h) 声明的五个类型安全的接口。保留 GPU 和温控依赖，加入 `ARMPlatformStandIn` 提供的共享 SMMU 锁。原有 E、I 及发布路径不变。

## 适配边界

[core.patch](core.patch) 保留本地权限检查、GPIO 读写逻辑、触控芯片识别、固件校验与休眠后重新加载。使用本地 `nt36536-xn242.bin` 的原路径和填零到 258048 字节后的摘要，SRAM 分段和 CRC 对应本地 [原固件适配](../patch_y700_touch.py)。[Route.inc](Route.inc) 通过实际成员读取笔设备及在场状态，逐字段转换触点。恢复、睡眠和卸载均从统一取消入口释放指针。GPIO 速度上限采用上游板级设定 10 MHz，DMA 目标为 9.6 MHz。未接入对方独立虚拟键盘、探测模式、手写笔协议或 FIFO 运行路径。

DMA 仅映射专用收发区，睡眠前停止传输，唤醒时检查并按需重建映射。若重映射失败并要求保留缓冲区，已启用的 SE4 仍须停机。复位前清除旧中断，收发两路均须返回新的复位完成标志。无法确认停机时保留缓冲区，卸载时不重复访问失效的引擎。读触点中途切换至 GPIO 时，丢弃重读帧，释放笔并取消触点，再由唤醒状态机重载固件。

键盘模式 4–7 与真笔共用 HID 报告 ID 1。真笔进入感应区时先更新路由状态，再释放旧的模拟笔，最后提交真笔报告。GPIO 触控帧校验失败时立即释放笔并取消触点，避免最后一次抬手丢失后一直按下。候选内部的 `y7_contacts` 传递按下、移动和异常记录的触点掩码，`y7_cancel` 传递丢帧标志，必须整对重编，不能混用旧对象。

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

[GPIO 中断状态](../y700-macos/drivers/common/tlmm/Sm8750TlmmIrq.h) 只读取一个锁存位。若 DOWN 和 UP 在一次读取前已合并，且控制器只保留 UP，回放只能观察到一次读取。不能据此推断真实按下或补发点击。实机还需检查控制器是否缓存多帧及连续中断的合并情况。

模型无法证明实际引脚、时钟、总线、内核私有 ABI、休眠恢复或交互延迟。上机前仍需逐项验证固件加载、DMA 错误回退、长按中断、接坞旋转和多次睡眠唤醒。旧版按固定机器码偏移工作的 [verify_touch.py](../analysis_y700/verify_touch.py) 仍供原版打包使用，不能用于签发本候选。

## 来源

[03-touch-pen-vkbd.patch](https://github.com/chenyuhao0628/legion-y700-gen4-macos/blob/0c58a093b16317806a316ee00e1ce1d38c12a14b/patches/v0.15.0-elden/03-touch-pen-vkbd.patch) 提供两份传输头、两组模型和传输实现，版权归 2026 chenyuhao0628、yzddMr6 及贡献者，适用 [BSD-2-Clause-Patent](../LICENSES/legion-y700-gen4-macos.txt)。[candidate.py](candidate.py) 固定补丁摘要并在临时目录提取所需部分。原触控和路由代码保留原有[触控许可](../y700-macos/drivers/board/erhai/touch/LICENSE)和逐文件许可。
