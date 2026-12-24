# TB322FC 长边 USB 3.2 Gen 2 独立模块

最初在 G v0.14.7 上独立验证。H 主线复用 [Gen2](Y700Gen2.h) 的混合模式，由[主机适配层](../y700_dual/MixedHost.inc)接入长边 D/F 扩展坞。独占 USB-only 入口仍为实验用途。实机 10 Gbit/s 协商与传输尚未验证。

同一隔离目录的 [DP 画面、DP 音频与 USB 3 共存方案](coexist/README.md)另有入口和测试。下面的独占条件仅针对 `y700::Standalone`。扩展坞协商到 D/F 时使用 `y700dock::Dock` 统一持有公共 PHY，两者不可同时接管硬件。

## 定位依据

- [G 版启动记录](../../peripheral-build/g/locked/session.log#L168)中，USB3 PHY GDSC 为 `fa222800`，参考时钟为 0，AUX、COM_AUX、PIPE 均为 `88000000`。该次启动没有读取 QMP，无法据此判断它的复位状态。稍后[设备模式选择 UTMI](../../peripheral-build/g/locked/session.log#L218)，QSCRATCH GENERAL_CFG 为 `0x0d`。
- [此前的主机记录](../../peripheral-build/r3.3/locked/desktop.log#L102)中，切到主机后仍为 `0x0d`。USB 2 根端口为 1，USB 3.10 根端口为 2，未记录两条 PSI 的内容。[原 hostSwitch](../y700-macos/drivers/soc/usb/host/Sm8750UsbHost/XhciHost.h#L146)传入 `utmiAsPipe=false` 时会保留先前的选择位。[重放测试](test_host.cpp)覆盖此情形。
- [stock_phy.py](stock_phy.py)校验本机原包的 vendor_boot.img 和 dtbo.img，合并 51 号覆盖层和 8 个匹配的基础设备树，核对 QMP 地址、GPIO61、L2D、L3G 和供电域，比较 166 对寄存器调谐值。生成的 `stock_phy.inc` 只保留在本机。

## 与 DP、双口切换的边界

1. [Route](Y700Route.h)只接受已选中长边 UCSI 1、处于主机角色、明确支持 USB 数据且状态新鲜的连接。要求完整的 USB-only 通知，方向与独立 CC 读数一致。短边、纯充电、角色变化、过期、DP 或 USB+DP、未知方向都无法启动。使用电源服务给出的拔线计数可以识别两次采样之间的快速重插。
2. [Grant](Y700Grant.h)按连接代次、方向和已确认的 DSP 端口绑定一次独占使用权。在成功取得授权前不读写硬件。DP 或双口换路需要控制器时，所有者先撤销授权，原路由和供电保持到恢复成功为止。撤销不会抢走清理时需要的权限。
3. [ClockBus](Y700Clocks.h)仅在供电已稳定、DWC3 已停机、USB3 独占时开启参考时钟和两个 AUX 分支。检查公共区处于 USB 模式、COM 和 PCS 在复位、无外部覆盖。仅允许使用既有 PHY 时钟源，或在 PIPE 已关闭时将 XO 切到 PHY，随后开启 PIPE 分支。参考 [SM8750 GCC 的 PIPE 时钟和父时钟表](https://github.com/torvalds/linux/blob/master/drivers/clk/qcom/gcc-sm8750.c)。不写共享稳压器、GDSC、物理端口路由或外部复位线。
4. [USB 会话](Y700UsbSession.h)在独占期间使用组合 PHY 的公共控制位选择方向，保持 DP 复位。不会编程 DP PLL、DP 发送器或 DP PCS。[QMP 初始化](Y700Qmp.h)使用原厂表，等待 PCS 就绪和 PIPE 有效，再以关钟、选源、开钟的顺序将 `0x0d` 切到 `0x04`，调用原项目角色切换函数。顺序参考 [Qualcomm 组合 PHY 驱动](https://github.com/torvalds/linux/blob/master/drivers/phy/qualcomm/phy-qcom-qmp-combo.c)。
5. [退出路径](Y700WarmPhy.h)在所有者确认 DMA 和中断停用、xHCI 确认停机后才切回设备模式，恢复 UTMI、停止 PCS、还原公共控制字段并逆序还原本次更改的时钟位。静态调谐值留在复位后的 USB PHY 中。恢复失败时保留授权和进度，禁止强行交还控制器。

## 单独调用

在一个串行工作线程内为同一物理组合 PHY 长期保存一个 `y700::Standalone<KernelHal>` 和一个 `y700::Route`。平台提供现有 HAL 的 `rd`、`wr`、`glueClocked`、`delayUs`、`sleepMs`。本模块不注册回调，不接管原事件循环，也不启动 xHCI 或操作 DMA。

- 从已提交的连接快照调用 `route.status(observation, now, selected, presence)`，有拔线计数时持续传入。DSP 消息到达时立即记录 `route.epoch`，再调用 `route.event(notification, capturedEpoch, mapped, now)`。时间为单调毫秒。必须独立标定 `mapped` 和 GPIO61 的 CC1/CC2 极性。测试中的 DSP 端口 0 为模拟值，不能根据 UCSI 1 或 xHCI 2 推算。
- 控制器所有者在普通 `ControllerLoan` 的 `starting` 阶段、设备端已释放后调用 `start(loan, resources, route, now, selected, mapped, cc, policy)`。必须真实持有 `Resources` 要求的电源、路由、DP 空闲和防睡眠条件。所有字段默认拒绝。若电源域或 L2D/L3G 未就绪，本模块不会强制上电。
- `idle` 表示未接管或已经回退，原策略可继续处理 USB 2。`training` 表示已完成主机切换，由原主机栈启动 xHCI，再调用 `poll(route, now, selected, cc)`。不得在没有核实路由和独占权的情况下复用先前状态。
- [LinkWatch](Y700Link.h)只读 xHCI。根据 Supported Protocol 和 PSI 解码实时 PORTSC，要求主机运行、已连接、端口使能且两次 U0 采样至少相隔 20 ms。USB 3.20 的 10 Gbit/s 还要确认 PORTLI 收发各一条通道，排除 [Gen 1×2 与 Gen 2×1 的歧义](https://github.com/torvalds/linux/blob/master/drivers/usb/host/xhci-hub.c)。`gen1` 和 `gen2` 表示 5 和 10 Gbit/s 的协商速率，实际吞吐另测。测试中的 PSI、链路状态和方向来自模型。
- 新的 DP、换口、拔线或睡眠请求由所有者调用 `withdraw()`，可以异步调用。返回 false 时仍须等待清理。首次采样后连续 2 秒未能确认链路、授权撤销、方向变化或时钟丢失都会请求 `drain`。停止主机、DMA 和中断后调用 `finish(true)`。若返回 false 或处于 `blocked`，保持现有电源及路由，待停机与恢复条件具备后重试。只能在清理成功后将共享资源交给其他功能。

## 离线复现

在当前目录运行。需要 fdtget、fdtoverlay、Apple clang、带 tomllib 的 Python 和项目 LLVM 工具链。若本机尚无调谐表，先运行 `/usr/bin/python3 -B stock_phy.py`。可用 `--stock` 指定原包目录。

```sh
/usr/bin/python3 -B stock_phy.py --check
bash test.sh
bash check_arm.sh
bash check_isolation.sh
```

- `--check` 在临时目录重新提取并逐字节核对原表，不改写镜像或现有表。
- [test_gen2.cpp](test_gen2.cpp)覆盖两种方向、5/10 Gbit/s、G 版时钟状态、长时间低功耗、DP 撤销、双口换路、异常寄存器、停机和恢复重试。沿一次完整启动逐次注入中断，本机模型为 193 个写入点。测试脚本还运行底层和原主机测试，启用 ASan、UBSan。
- [check_arm.sh](check_arm.sh)检查四个 arm64e 入口和外部依赖，只允许五项 HAL 操作及编译器运行时符号，拒绝裸 br 或 blr。临时对象不会链接到内核集合。
- [check_isolation.sh](check_isolation.sh)复用原 DP 和双口测试，在临时目录编译并执行。该测试验证原有回归用例，无法代替真实并发换路或显示器热插拔。

## 实机验收尚缺的证据

先标定长边直连 USB-only 设备正反插的 DSP 端口、mux 和 GPIO61，验证共享资源所有者的实际授权、上电和停机顺序。后续获准接入测试环境时，使用已验证支持 10 Gbit/s 的设备和线缆，记录两种方向的 PSI、PORTSC、PORTLI、读写校验和吞吐，再检查 Gen 1、USB 2 回退、DP 插拔、双口切换、调试口恢复和待机功耗。本目录没有生成可刷入镜像。
