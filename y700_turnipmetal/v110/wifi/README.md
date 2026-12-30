<!-- SPDX-License-Identifier: LicenseRef-MITNC-1.1 -->
# TM110 FC Wi-Fi：普通流量 64 位累计与状态窗口

来源：OnePlus system [1.1.0 / 7e6ee04](https://github.com/yzddmr6/onepluspad-2pro-macos/commit/7e6ee045c7da64aacc8f24fb7ec8e6a7ea2e34e0)，其中 [d925428](https://github.com/yzddmr6/onepluspad-2pro-macos/commit/d9254280a43ec5135228539680534bad29aa5bf1)（percyHu1997）将 RX/TX byte totals 与窗口增量均升至 64 位。使用 Y700 自己 v100 的 `wifi_candidate.stage`，而非覆盖 FC 板级配置；保留原生成源码的 BSD-2-Clause-Patent 许可证和作者声明。不修改网络连接、认证、加密、固件、板级射频或扫描逻辑。

## 代码层

| 真实生成代码 | 1.0.1 问题 | 本分支增量 |
| --- | --- | --- |
| `WifiDp.h::DpStats` | 普通 RX/TX 数据通路以 32-bit 字段累计字节，4 GiB 回绕 | 两个字段均为 uint64_t。实际 RX/TX 成功路径的 `+= length` 原样保留；失败的描述符或提交不增计。 |
| `Sm8750Wifi.cpp::RateWindow / level8Rates` | 原来以旧的 32 位累计值、零时间哨兵和窄速率差判断重启；同时间或倒退的样本仍覆盖基准 | 字节总量和基准全宽；显式有效性使时间零可作为起点；同时间/更旧样本不覆写；任何累计量回退都会跳过该区间并建立新基准，保留原来的 `renew(gRates)` 重置路径。 |
| `rateKbps`（FC 自有） | 大跨度的 64 位字节数直接乘 8 也可溢出 | 商与余数法避免 uint64_t 溢出，不产生目标专用 128 位除法依赖；保持原日志 uint32_t kbit/s 端口、超过上界则饱和。32 位帧计数回绕保守跳过一次区间，不捏造帧数、速率或复位时间。 |
| `level8Status` | 字节总数只打印 %u | 仅两个字节统计位置改 %llu 和明确转换；其他信息不变。 |

原公开头文件声明数据通路由 ladder thread 单 owner 推进，保留这项所有权，不引入新的共享读写线程。离线并发测试各自独立的 4 个 RateWindow，不声称同一窗口的无锁并发安全，也不能证明目标 IRQ/线程调度行为。跨代的计数器重启若未能从所有权、现有重置路径或计数下降观测到，不能仅由累计字节推断。

## 独立复现

需要本仓库、旧 system 固定 `c19de4b5e850b762a1ce3d471b4d2b8133ddfad8`、新 system 固定 `7e6ee045c7da64aacc8f24fb7ec8e6a7ea2e34e0`。从仓库根目录执行，输出须在输入目录外且从未存在：

```sh
python3 -B y700_turnipmetal/v110/wifi/run.py \
  --system101 /path/to/system-1.0.1 --system110 /path/to/system-1.1.0 \
  --out /tmp/fc-wifi110
```

候选源写到 `wifi/y700-macos/drivers/soc/wifi/Sm8750Wifi/`，仅在完整回放通过后替换两份文件，并写出 `verification.json`。严格核对原 canonical v100-FC stage 的两个 SHA-256；完整路径和新旧摘要见记录。若错误来源或旧文件发生漂移，程序停止。没有安装包，也没有目标链接。

| 实测项目 | 结果 |
| --- | --- |
| 同一 34 项实际生产路径判断（普通合成 Ethernet ring RX/TX、拒绝错误帧/未准备好提交、重复轮询、真实 rate 和状态日志；双向跨 4 GiB、大于一圈、时间零/重复/倒退、复位、帧统计下降、极端饱和） | 旧 15 失配，新 0 |
| 新 rate 数值极端及随机样本，独立 128 位数学 oracle | 80,000 / 80,000 |
| 4 个独立观察窗口在并发主机线程中的起始、重复拒绝、新样本接受 | 240,000 / 240,000 |
| 对两份实际生成输入分别注入漂移 | 2 / 2 拒绝 |
| 实测宿主 | Linux x86_64 G++ 14.2.0，ASan + UBSan，LeakSanitizer 关闭（ptrace 环境），无泄漏、真机性能或真实网络结论 |

输出 `WifiDp.h` SHA-256 `2b9cce1a28f7bff5ab92f04f9b59ed446fa0d2f76eb79441d81fb01b7b46e2c8`；`Sm8750Wifi.cpp` SHA-256 `be0d96f04683bd658812dfcda9981d2cdfe7d6d5aaeda503807eb585c1c713c8`。

**未迁移/未验证：** 上游 AWDL 信道调度与关联中按需扫描（`6c62c82`、`d86c31c`）仍需 FC 对扫描、关联生命周期、板级频段策略和硬件切换时序的独立验证；本轮不打开无线、不切换信道、不读取用户通信或日记、不处理认证。无需改动任何 Wi-Fi 连接状态来实现以上统计修正。主机 mock 不是 Wi-Fi 实机测试，不能由此宣称 AirDrop、速率、连接或网络性能提升。
