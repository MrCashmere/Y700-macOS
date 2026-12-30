<!-- SPDX-License-Identifier: LicenseRef-MITNC-1.1 -->
# FC/TM110：关联态扫描生命周期

来源：[OnePlus d86c31c](https://github.com/yzddmr6/onepluspad-2pro-macos/commit/d86c31cb9387281d2f22fe01c85b44be523b9803)（yzddmr6，系统 1.1.0）。基于本分支 64 位统计 lane 的实际已生成 FC 源树，不替换 FC 板表、信道规则或连接实现。沿用被生成代码的许可证与作者声明。没有改变采集权限、认证/加密、设备操作或安装路径。

* `Sm8750Wifi.cpp::bgScanTurn`：周期扫描计时器仅在 idle（无关联）生效。保留 FC `bgScanS` 配置与禁用值、初次 fast/menu arm、弱信号 edge 的既有条件及显式 live ask。默认 120 s，快速 idle 通常 30 s，仍受 FC 原设置影响。T-18 完整关联态按需扫描仍维护扫描 list round，并保留当前连接的 BSSID。
* `bgScanEvent`：首次当前 terminal event 锁存；重复完成/取消不能覆盖第一终态，前一交替 ID 的迟到过滤不变。两次 ID 重用后极晚事件不能由现 ABI 确定，此处不臆造新协议。
* `bgScanTurn`：本地 stop 与已到达的完成事件竞争时，stop 赢，不发布结果、不推进有效 aging round；无溢出的持续时间计算与下个期限加法饱和。
* `WifiNameScan.h::nameScanEvent/nameScanRun`：已有 `scanCompleted` 判断取消等 reason，不把已取消结果计为成功；原首次终态锁存和名称擦除不变；消除 deadline 加法环绕。
* `liveScanTurn` 函数体、初始 arm、idle 调用和弱信号 arm 条件原样。真实共享 BeaconSignal 阈值边沿回放。未修改 WifiWmi 边界解析或协议。

## 复现

先执行 [64 位 lane](../wifi/README.md)，使用固定公开 OnePlus 1.1.0 system `7e6ee045c7da64aacc8f24fb7ec8e6a7ea2e34e0`：

```sh
python3 -B y700_turnipmetal/v110/wifi_scan/run.py \
  --wifi /path/to/previous-wifi-output --system /path/to/system-1.1.0 \
  --out /tmp/fc-scan110
```

核对上一阶段固定提交、0 失配、实际产物摘要，再核验四份实际依赖文件。回执和摘要仅用于本地阶段间一致性，不构成发行者签名。真实回调 `bgScanTurn/bgScanEvent/liveBgEnded/nameScanStop/userStopScans` 及真实可移植 `WifiNameScan.h/WifiWmi.h` 在主机使用合成队列、合成事件、固定时钟、人工名称和发布计数器回放；仅传输、日志、设备端为测试端点，不模拟 Apple IO80211 或固件可运行。

| 初次实际执行 | 旧 | 新 |
|---|---:|---:|
| 同一组扫描生命周期、timer/idle/connected、忙队列、主动请求、取消/前一 ID 迟到/重复终态、重连、过期、保护关联对象、WMI 长度/截断、名称擦除、时间边界 | 365（10 失配） | 365（0 失配） |
| 四份依赖分别修改字节 | — | 4/4 拒绝 |

Linux x86_64 G++ 14.2.0，ASan+UBSan（ptrace 环境 LSan 关闭，无泄漏验收）。实际候选输出 SHA-256 `Sm8750Wifi.cpp` 为 `efbf7f8cd48d1bad0aa3a7d5b25cccbc884c2ce22737e49c64d57fe11e65c305`；`WifiNameScan.h` 为 `8ef778a8b6e2804fbb103aff6a11ca0bbafec92883c2f48d600d8be310313f90`。上一阶段 64 位统计 header 不变。

**仍待验证：** Apple IO80211 真实异步回调、FC 实机扫描与连接转换、射频时序、真实固件 stop 确认和极晚事件延迟。没有启用 AWDL 信道调度、没有无线连接或流量捕获、没有用户 SSID/凭据读取，无真机、目标链接或安装包。
