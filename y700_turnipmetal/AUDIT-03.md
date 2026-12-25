<!-- SPDX-License-Identifier: LicenseRef-MITNC-1.0 -->
# TurnipMetal 03 首轮离线故障核查

这份记录与本页列出的镜像对应 `ff12e92`。复验旧产物请使用该提交的校验器。后续的 DP 和 MMCX 修复见[恢复路径复验](RECOVERY-03.md)。

比较基准为 [首版 03](VALIDATION-03.md) 的 `51f245e`，包含 PowerKit 05。目标为 TB322FC 16 GB / 512 GB 的 v4 布局。本次复用本地 I 工作目录及已固定的 v0.15.0 源码。未从空目录重新导入 E / I，未连接设备。以下故障均来自宿主模型。

## 复现与修复

| 场景 | 修复前的观察 | 现在的处理与回归测试 |
| --- | --- | --- |
| 编码输入被拒绝 | 模拟 IOSurface 加锁失败，仍提交 1 帧，随后执行了一次无效解锁。 | [会话测试](tm03.py)验证拒绝时不映射、不解锁、不提交。GPU、解锁或内存收尾失败时，归还 RAW 槽并释放引用。 |
| 解码帧交付 | 普通复制和分片共用忽略锁结果的函数。另一次故障注入确认，零拷贝写锁解除失败仍会交付帧并增加成功计数。 | [解码测试](test_decode_access.inc)执行构建时提取的复制与直接交付代码，检查整帧和分片、VPU 释放失败、解锁失败及两者同时失败。只有正常完成才能交付成功。 |
| 刷新率与 DP 带宽 | 内屏升档预申请失败后，双屏合计值没有恢复。 | [带宽测试](test_bandwidth.cpp)覆盖 4,000 次并发更新和申请失败。写入时序前失败在锁内恢复旧值，已写入但未确认时保留较高值。 |
| DP 单路停流 | 基础版在 INTF0 停止、CTL1 仍报告取帧时提前释放两个槽。 | [外屏测试](test_external.cpp)分别编译普通版和接坞休眠版。停流未确认时保留映射、两个直扫槽和带宽，拒绝新模式。再次确认成功后才回收。 |
| UBWC 内屏截图 | 读回期间出现待翻转帧，翻转计数未变，仍返回稳定。 | [读回测试](test_readout.cpp)在复制中插入翻转、待翻转或暂停。拒绝不稳定结果，检查所有引用归还。 |

另有两处防护。编码 GPU 等待使用 [20 ms 分段、900 ms 总预算](VideoWait.inc)，分段之间检查会话退出。内外屏提交新帧向 GPU 传入 2 秒截止时间，刷新只轮询。这些期限约束 GPU 等待，不能保证整个会话退出或显示恢复的耗时。

PowerKit 冷恢复在带宽申请失败后重试一次。[恢复测试](../y700_powerkit/test_platform.cpp)注入一次失败后能继续，连续两次失败时两条内屏链路保持暂停，保留带宽请求并记录 `Y700 DPU: wake bandwidth unconfirmed`。此时可能需要重启，尚未验证实机自动恢复。

## 回归结果

- 仓库检查及 8 个构建测试通过。编码和解码故障测试在 ASan / UBSan 下连续通过 5 轮。另行回归 02 的显示模型和基础版镜像。
- 253 个着色器、368 项 GPU 恢复、16 种刷新率组合及 96 项失败恢复通过。内屏双 VIG、外屏 720p / 1080p / QHD / UHD 和 QHD 240 Hz DSC 模型通过。保留原有高分辨率复制策略。
- PowerKit 双路扫描 532 项和冷恢复 1,374 项通过。外设检查覆盖 UFS、相机、触控 DMA、USB、DP 音频和供电遥测。
- 独立回读五份镜像，逐份核对 I 的 138 个模块、内核调用、Project 文件与签名、设备树、Data 和传感器包。与对应首版 03 对比，内核已更新，头部参数、启动参数文件、设备树与传感器包逐字节相同。四档 PowerKit 共用内核、RAM 盘及信任缓存。
- 校验器拒绝首版和缺少零拷贝修复的中间版内核。在基础版与 safe 的内存副本中逐一清除三处视频和 DP 标志，并单独从 safe 副本清除唤醒带宽标志，校验器均拒绝通过。五份实际镜像通过 248 项离线 OTA 检查，其中本地恢复演练使用 safe。

## 本轮 BOOT.BIN

| 配置 | 字节 | SHA-256 |
| --- | ---: | --- |
| 基础版 | 168613496 | `ed267c2d8e98879fc8a0b1a947f39c14fde72c2de019df943e081be2b575ec0b` |
| safe | 168589100 | `93a4c3d2e1f41b1b2794af5a4e2cb2fd1638cf4ca69c6146a0750e42d500109b` |
| charge | 168589100 | `af7e88fc328e6d37481ae0142a6deecc6d9be6482dfc18fa184add4031c92290` |
| panel | 168589100 | `4c997aacaca7f2cfe365bd0ba8ac289b990f19cc5a723ef5e58198e0079d3443` |
| full | 168589128 | `845125c9606772b81b08409bc2bd07e81129bc7de1238663a8463f88c7f08671` |

摘要只对应本轮产物。复验需具备[本地构建条件](README.md#本地构建和回读启动候选文件)和 [PowerKit 依赖](../y700_powerkit/README.md#源码构建)。在仓库根目录使用 Bash。重建时为 `out` 选择新目录，已有产物直接从 `--verify` 开始。

```bash
set -euo pipefail
out=../turnip-build/TB322FC-TM03-offline-fix
lab=y700_turnipmetal/lab.py
bash check.sh
python3 -B y700_build/test_build.py
python3 -Bu "$lab" --tm03 --ports --host-only
python3 -Bu "$lab" --tm03 --powerkit all --host-only
python3 -Bu "$lab" --tm03 --boot "$out/base"
python3 -Bu "$lab" --tm03 --powerkit all --boot "$out/PowerKit-05"
python3 -Bu "$lab" --tm03 --verify "$out/base"
python3 -Bu "$lab" --tm03 --powerkit all --verify "$out/PowerKit-05"
(cd "$out/base" && shasum -a 256 -c SHA256SUMS)
(cd "$out/PowerKit-05" && shasum -a 256 -c SHA256SUMS)
bash y700_ota/test.sh "$out/base/EFI/DARWIN/BOOT.BIN" \
  "$out/PowerKit-05"/{safe,charge,panel,full}/EFI/DARWIN/BOOT.BIN
```

实机仍需核对 IOSurface 返回值、长时间录屏和中途退出、解码画面、切帧截图、DP 热拔插、双屏功耗及深睡恢复。以上记录不覆盖其他内存和存储组合。
