# FC H4 控制器状态：1.2.0 候选

本候选从已验证的 FC1.1 v110/radio 导出，而不是替换 OnePlus 板级文件。来源 [S120 9eb8d9f](https://github.com/yzddmr6/onepluspad-2pro-macos/commit/9eb8d9f999ff92e6c82494307d40bd36a8766b13)，固定 S120 f54fbf6。source-lock.json 逐件冻结 32 个文件，其中实际生产修改仅 ErhaiBtHciShim.h，三个旧测试按新的状态语义更新，另一个 bringup 假板测试仅修独立夹具。旧板级 BSD-2-Clause-Patent LICENSE、UPSTREAM 和现有实现仍保留。--tm120 stage 在 fc-radio/ 生成候选，主仓库源码默认/工具、FC 8-bit 和硬件电源默认不变。

- pullFrame() 不等于控制器收到命令。沿用 FC finishFrame，只在 consumeForwarded 成功送出正常 HCI Set Random Address 后记一个待答。CC 成功确认，CC 或 CS 失败回收一项；CS 成功仍待 CC。失败的旋转不会抹掉先前确认地址。
- FC 无线串口可以 park，准备好的帧可能被取消后从未发送。将正常 HCI Reset 的 controller-state 清理也移至确认送出（不改实际 UART、供电、固件或重置协议）。
- 真实 scan flush 队列中的旧 TTY 拒绝事件在关闭时仍通过 existing RX framer 更新控制器状态；未接受的末尾片段继续维持边界。独立验证扫描、广告两个 hold/flush 路径、分段、无 RX 预算、局部接受、会话关闭。译码中的命令完成不能回送给下一 TTY。
- 不删除 FC 原有 SCO path、LE connection-update mask、扫描事务和 pending credit、WCN7860 路线、GET/SET 命令过滤及 UART park。原 BT address per-set cache 策略未改动，也未把不同 opcode 的事件视为同一个完成。既有对 per-set 地址队列的生命周期处理另需独立专门验证；实际控制器多个同 opcode 异步答复的顺序仍由 HCI/UART 保证，不虚构额外事务 ID。

测试命令（只读公开源码、全新目录、不接平板）：

    python3 -B y700_turnipmetal/lab.py --tm120 bluetooth --out /outside/repo/new-bt

新增 **217** 个有名场景 / **7,722** 个条件断言：旧实际 FC 候选 **890** 处差异，新目标源码 **0**。这些不是 890 个独立 bug；旧测试必须报告原样的控制失败且不产生 sanitizer 错误。另重放既有 198 项直接扫描与真实 worker 8 项、HCI/ATT/MTU/H4/UART/NVM/睡眠/bringup 原逻辑。正式 hosted Linux 需要 ASan、UBSan 和 LSan 全开启。本机报告明确给 exit、源码 SHA+tree、每份日志摘要，不宣称蓝牙 RF、苹果框架、实机通话或设备休眠已接受。

## 真实旧反例与隔离控制

实际旧FC共84/217个场景、890个断言不符；按组分别为：普通分段回复21例/210项，双待答12例/120项，park/reset 6例/110项，关闭中的 RX 分段6例/60项，无关 opcode 回复3例/30项，hold/flush 28例/280项，直接扫描8例/80项。四份独立人为撤掉单个修正的源副本也必须失败：offer 时错误记地址成功81例/840项；拒绝不回收待答79例/790项；关闭清掉真实扫描答复7例/70项；未送出的 Reset 清状态3例/50项。各控制共用217个测试情境，**不增加217的计数**。

## 旧测试夹具的生命周期问题

既有 bt_bringup_host 与修改后的 HCI shim 无 include/生产依赖。整入口第一次本地回归在这项真实超时120秒；旧源码只加阶段输出的诊断也运行40秒仍停在 testLevels。这个测试将一个全局 Bringup 对象反复用于19个彼此独立的新 fake Board，导致上一块已销毁假板的 UART/控制器状态泄漏到下一夹具。只在每个新 Board 的原创建点把全局模型归零，保留全部现有断言、同一 Board 内 suspend/resume 与连续操作；同样的全套阶段诊断由开始到 testRawBackpressure、testAddress 全通过。未改 BtBringup、RPMh、真实供电路径、故障测试或超时。此项是**现有测试夹具**修正，不能计作手机/平板实际电源故障。
