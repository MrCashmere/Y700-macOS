# TB322FC 长边 DP 画面、DP 音频和 USB 3.2 Gen 2 共存

基线为 G v0.14.7。下文的 [Dock.h](Dock.h) 是离线联合模型。H 版通过[显示服务](../../y700_dp/LiveDock.h)、[USB 主机](../../y700_dual/MixedHost.inc)和[音频线程](../../y700_headset/DisplayAudio.inc)接入同一套硬件模块。保留原 Alt Mode 协商策略和双口选择，实机待验。

## 何时能同时使用

| 长边实际通知 | 画面及音频 | 数据 |
| --- | --- | --- |
| D/F，mux 3 | 最多两条 DP 通道，按实际训练速率及 EDID 选档。音频复用同一条 SST 链路 | 双口管理器选中长边并交出控制器后可启动 USB 3。速率以协商结果为准 |
| C/E，mux 2 | 保留原四通道 DP 路径和音频 | 不申请 USB 3，原项目可继续使用 USB 2 |
| D/F 扩展坞未接屏或 HPD 拉低 | 停止音频后关闭显示，可在重新接屏时再训练 | 保留已获授权的 USB 主机 |
| 数据交给短边 | 长边连接、AUX 授权和供电仍有效时，画面和音频继续 | 归还长边控制器，由原双口逻辑决定何时换路 |

按[项目的通道表](../../y700-macos/drivers/soc/dp/DpPort.h)和 [Linux QMP 组合 PHY 的分配逻辑](https://codebrowser.dev/linux/linux/drivers/phy/qualcomm/phy-qcom-qmp-combo.c.html#3808)处理 C 至 F。两通道 HBR3 的模拟 EDID 样例保留 1080p60、1440p120，滤去 1440p240 和 594 MHz 的 CTA 4K60 RGB8。其他显示器以重新训练和完整时序核对为准。音频限 [DP 音频模块](../dp_audio/README.md)支持的 48 kHz、16 位双声道 LPCM。Gen 2 表示 10 Gbit/s 链路，实际读写吞吐需单独测量。

## 共用资源的边界

- [Combo.h](Combo.h) 只负责 D/F。确认供电域完成上电、UTMI 已选、PIPE 关闭、COM 与 PCS 空闲后才切换。参考 [QMP 公共区的复位和方向顺序](https://codebrowser.dev/linux/linux/drivers/phy/qualcomm/phy-qcom-qmp-combo.c.html#3067)，在复位保护下设置方向与 USB3+DP 模式，再释放两侧覆盖和 COM 复位。只记录实际更改的 REF、AUX、COM_AUX 和公共字段，待显示与 USB 都退出后逆序恢复。
- [bridge.py](bridge.py) 用原 [prepare.py](../../y700_dp/prepare.py) 在空的临时目录派生 DP 桥。D/F 下桥验证授权、方向、时钟和 COM 状态，不写或回收公共区。DP 配置自身 PHY 和显示时钟，使用原 DPU 模式 3、训练、EDID 和模式筛选。健康 HPD IRQ 只读取状态。丢失均衡或需要重训时先排空音频。仅在出图成功后暴露本次连接的 EDID。
- USB 只使用自己的 PIPE、USB PHY、PCS 和控制器。原 [独立入口](../Y700Gen2.h) 仍拒绝 DP 通知。共存入口保留完整 D/F 通知，要求长边 UCSI 1、DSP 端口 0、主机角色、USB 数据能力、独立 CC 方向和本次数据授权都一致。无下游 SS 设备可继续等热插拔。已连接但未训练成功仍有两秒超时。按真实协议表和稳定 U0 样本区分 5 和 10 Gbit/s。
- 只通过原 [端口管理器](../../y700_peripherals/ports.cpp) 的 DP 接口取得长边 AUX。共存模块不选择 USB 数据口，不写 GPIO29，不接管 PAN 应答、SE5、耳机或短边控制器。

## 独立调用约定

[arm.cpp](arm.cpp) 列出平台需提供的接口。它是编译检查用的声明，尚未绑定真实 HAL。每个物理组合 PHY 只允许一位所有者，不能让独立 USB、正式 DP 和本目录分别接管同一硬件。除 `withdraw()` 之外的调用都需串行，显示切换须与翻页互斥。原有主机栈、帧缓冲和 ADSP 服务继续负责各自的资源与事件。

1. 在收到真实长边通知时绑定递增的 Alt Mode 代次。由所有者保证 L2D、L3G、GDSC、映射和防睡眠授权，确认旧使用者已退出，再调用 `open(ticket, raw, cc, power)`。`comboCurrent` 表示允许继续工作，`comboHeld` 表示保留原资源供清理。开局失败但 `active()` 仍为真时，需重试 `close()`。
2. `display()` 和 `startUsb()` 可按任一顺序启动。仅在外屏帧缓冲就绪且可安全访问显示寄存器时启动 DP。`catalog()` 返回当前有效时序列表，切档时提交同一代次中的完整时序。若需停音，继续处理音频收尾，再用相同请求重试 `display(want)`。目标模式失败会按当前 EDID 再尝试一次默认档。
3. 控制器已释放且普通 `ControllerLoan` 处于 `starting` 时，传入 `Data`、最新观测、单调毫秒与长边拔线计数。`dataCurrent` 对应当前选中口，`dataHeld` 必须覆盖原控制器映射和换路前的清理期。`training` 后由原主机栈启动 xHCI，再调用 `pollUsb`。每次归还后重新接管需要递增的路由代次和更新的 UCSI 序号。检测到快速拔插时还需新长边通知。
4. 出图后调用 `startAudio` 并提供独占播放窗口与 DSP 代次。用 `nextAudio`、`receiveAudio`、`audioSendFailed` 驱动原 GPR 通道。音频需要停止时继续收发至 `idle`。若 `needsDspRecovery()` 为真，保持映射和显示清理权限，只有平台确认旧 DSP 实例及 DMA 映射已失效后才可用 `recovered()` 收尾。
5. 换 USB 数据口只归还 USB。出现 `drain` 时要求原主机栈停机，在 DMA 和中断停止后调用 `returnUsb(true)`。还会检查 xHCI 停机状态。失败时保留原授权，直到 `dataFree()` 才允许物理换路。短边通知不会撤销长边 DP。
6. `notice(ticket,raw)` 处理长边 HPD 和通道变化，拒绝旧序号。方向或分配改变、拔线、睡眠时撤销整次授权。`withdraw()` 可异步取消，不访问寄存器。独立完成 USB 归还和音频收尾，重试 `close()` 至成功。若新分配只上报一次，可在清理结束后用新代次和完全相同的变更帧重新打开一次。

## 复现和验收

在 `y700_usb3` 目录执行。需要项目本地原包和工具链、Apple clang 与内核 SDK。构建脚本只在临时目录生成 DP 副本和对象，首次缺少原厂 USB 表时由本地提取脚本生成忽略文件 `stock_phy.inc`。

```sh
bash coexist/test.sh
bash test.sh
bash check_arm.sh
bash dp_audio/test.sh
bash check_isolation.sh
bash ../y700_headset/test.sh
```

[共存测试](test.cpp) 使用 ASan 和 UBSan。[主机模型](model.py) 取自同一次 arm64e 编译的 DP 桥源码，[模拟寄存器](sink.cpp) 与 USB 和音频共用，运行实际 DP 配置、训练、出图与回收代码。[端口测试](ports.cpp) 直接引用原端口管理器，替换系统锁和物理 FSA。模拟覆盖正反插、两种启动顺序、64 次数据归还与重接、健康及异常 HPD、切档回退、D→F→C、音频停机失败、USB 单独故障和 27 次公共区故障注入。原双口策略另由原项目测试验证。

尚需授权接入测试环境后确认实机 D/F 报文、CC 极性、供电和控制器归还时序。用支持 10 Gbit/s 的扩展坞、线缆和设备，在正反插下同时检查外屏画面、实际出声、PSI、PORTSC、PORTLI 和持续读写校验。再检查拔屏、换口、重新协商、待机恢复和四通道直连。主机模型模拟了寄存器响应、AUX 传输、DPU、DSP 回执和 xHCI，无法验证真实信号、音质或吞吐。
