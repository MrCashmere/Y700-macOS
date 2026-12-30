# FC H4：等到控制器确认再改变低功耗扫描状态

来自 OnePlus v1.1.0 的 [e9aecf0](https://github.com/yzddmr6/onepluspad-2pro-macos/commit/e9aecf0b5af2fb13aceb58524926af1626778050) 和 [848ba02](https://github.com/yzddmr6/onepluspad-2pro-macos/commit/848ba02e97fd22514b42e72eacf7fe3f992c52a5)，局部移植到 FC 已生成的 `ErhaiBtHciShim.h`，补丁保留 [BSD-2-Clause-Patent 许可](LICENSE.bt)。[c98454b](https://github.com/yzddmr6/onepluspad-2pro-macos/commit/c98454b044f72acd112cb1fb792dafaeddb489a9) 的「翻译中的 HCI 命令不空转」原先已经在 FC worker 中，**没有重复合并或计算收益**。

- 原来一准备转发标准 LE Scan Enable，FC 就把扫描标成成功。现在只在完整帧确已转发时记录在途请求：相符的 Command Complete 成功才更新；被拒、无关答复、已取消的帧均不改状态。
- 另一个扫描命令可以已经完整存在 shim 内，但仍需等待前一命令结果。等待时不因 TTY 有更多字节而忙转；正确答复到达后，即使 TTY 里一个字节都不剩，也把 shim 自身持有的命令列为就绪。此项是 FC 的本地补充。
- 关闭客户端不会清掉已发命令的控制器所有权，也不让新客户端接收旧翻译应答；放弃未发的后续命令，不冒充历史客户端的 drain credit。不改硬件供电、时钟、UART IRQ、发帧截止时间、配对、固件状态或板级校准，也不记录设备地址。

## 验证

```sh
python3 -B y700_turnipmetal/v110/radio/run.py --out /tmp/fc110-h4
```

输入是本仓库历史公开对象 `7fd1e81b41c9795f7cb82776fdac843db0c66813` 和既有 TM100 生成器，不需要上游图像或外部设备。新的输出目录中含完整生成源和仅在成功后产生的 `fc-scan-result.json`。两个改动文件以及未改的 FC worker、帧完成和 LE 板策头文件都核对精确内容。

| 离线证据 | 旧 → 新 |
|---|---|
| 同一真实 shim 接口，经典/扩展两类直接扫描、启停、成功/拒绝/无关答复、1–7 字节分段、转发/不转发、TTY 关闭及控制器复位；198 场景、3134 断言 | 1136 → 0 个失配 |
| 从真实 `Sm8750Bluetooth.cpp::run` 取出 pump 后的睡眠/立即调度判断，连接真实 shim，仅将 TTY、计数器、IRQ 睡眠边界替换为可观察的主机对象；8 场景、72 断言 | 24 → 0 个失配 |
| 完整的 `hci_shim`、`h4_att_mtu_replay`、`h4_decoder_replay` 现有源套件 | 三套通过，包括 FC 原有 256+1024 项 LE 板策 |

GCC 14.2 的 AddressSanitizer + UndefinedBehaviorSanitizer；云环境 ptrace 不兼容 LeakSanitizer，运行时另设 `ASAN_OPTIONS=detect_leaks=0`。这里验证的是**该不该睡、何时重新发包**，不是机器真的执行过休眠，不能换算成 mW、续航、空口吞吐或连接成功率。未连接或引导任何设备。
