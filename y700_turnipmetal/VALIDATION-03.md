<!-- SPDX-License-Identifier: LicenseRef-MITNC-1.0 -->
# TurnipMetal 03 首版离线验收

以下是 `51f245e` 的历史记录。复验这里的旧镜像请使用该提交的校验器。当前代码要求内核包含后续修复，参见[首轮离线核查](AUDIT-03.md)和[恢复路径复验](RECOVERY-03.md)。

本次测试针对 TB322FC 16 GB / 512 GB 的 v4 布局。源码基于 PowerKit 05 的 `a6a9498` 和上游 v0.15.0 的 `c5dee36`，使用 Apple Silicon、macOS SDK 27.3、Apple Clang 21.0.0 和 Python 3.12.10。使用本机已有的 I 工作目录，先验证 I 内核逐字节一致，再替换组件。未在空目录重新导入厂包，未连接或写入设备。

## 结果

| 项目 | 已通过的检查 |
| --- | --- |
| 编码与解码 | AVC、HEVC 8/10 位、分片与回退。GPU 等待失败时不读取输入且不泄漏引用。854 × 480 的 NV12 案例请求 647,168 字节。解码合约与直接路径模型覆盖 P010。 |
| 带宽 | 双 CPU 簇回调、4,000 次并发显示更新、刷新率切换前申请失败、锁存未确认、DP 停流失败、休眠与恢复。 |
| Metal 与内屏 | 253 个着色器通过主机一致性检查，GPU 恢复模型通过 368 项。16 种刷新率组合、96 项切换失败恢复、双路 VIG 和 UBWC 地址检查通过。 |
| 外屏与外设 | 720p、1080p、QHD、4K、QHD 240 Hz DSC，S1/S2 映射、解码故障、断连与重连。UFS、触控 DMA、USB、DP 音频、供电遥测和充电策略的原有检查通过。保留高分辨率默认复制策略。 |
| 截图 | 使用实际读回函数和模拟映射，检查翻转中、表面拒用、映射失败、复制中断、切帧和引用释放。校验元数据及像素块、长度和访问权限，构建并签名核验 arm64 客户端。 |
| PowerKit 05 | 双路扫描故障模型 532 项，冷恢复模型 1,374 项。四档共用内核、Project、Data 种子和信任缓存。OTA 测试读取全部五份镜像，使用 safe 运行本地恢复测试。 |
| 完整回读 | 五份镜像均保留 I 的 138 个模块及其可执行状态。逐一核对内核调用、设备树、APFS 文件和签名、传感器包、USB、DP 和外设。与对应 02 版本比较，启动参数只增加 `native-gop-display-shot=1`，传感器包相同。旧 02 基础版回读也通过。 |

在内存副本中分别移除视频、DPU、Thermal 的执行段内容，或清除解码及截图标志，五项异常都触发回读拒绝。未改动输出文件。

## 本次本地构建的 BOOT.BIN

| 配置 | 字节 | SHA-256 |
| --- | ---: | --- |
| 基础版 | 168613496 | `7effa51dbe6423373a9af264f3848137af24a8952f88cef8fdfa84e15ae01c30` |
| safe | 168589100 | `75cbbfd92a0e6408ffe93d8769ea911118b0dfeee03d7d2e964865a1d4f2e0a7` |
| charge | 168589100 | `db379e87d58a056bf68136060f2a38de1a6fa3c1691e6e80f2bd0cf7f20574ab` |
| panel | 168589100 | `1810126c77c038f1f6dc62c87fb2c61b760a5c9bfe7cddfc45fec86c3587ecb2` |
| full | 168589128 | `9144700824747937f4bba12d2956a4da3d3e2db535daf599275551bb3af46eb6` |

摘要仅用于核对本次本地输出。重建时 APFS 元数据等可能发生变化。基础版未启用 PowerKit 的更新策略。四档请配套使用本次构建的 `tools/y700-ota`，旧工具不认识截图开关。

## 复验

按[基础版说明](README.md#本地构建和回读启动候选文件)和 [PowerKit 构建说明](../y700_powerkit/README.md#源码构建)准备工具、环境和本地输入。在仓库根目录运行以下检查。

```sh
bash check.sh
python3 -B y700_build/test_build.py
python3 -Bu y700_turnipmetal/lab.py --tm03 --host-only
python3 -Bu y700_turnipmetal/lab.py --tm03 --ports --host-only
python3 -Bu y700_turnipmetal/lab.py --tm03 --powerkit all --host-only
base=../turnip-build/TB322FC-TurnipMetal-03
power=../turnip-build/TB322FC-TM03-PowerKit-05
python3 -Bu y700_turnipmetal/lab.py --tm03 --verify "$base"
python3 -Bu y700_turnipmetal/lab.py --tm03 --powerkit all --verify "$power"
(cd "$base" && shasum -a 256 -c SHA256SUMS)
(cd "$power" && shasum -a 256 -c SHA256SUMS)
bash y700_ota/test.sh "$base"/EFI/DARWIN/BOOT.BIN "$power"/{safe,charge,panel,full}/EFI/DARWIN/BOOT.BIN
```

仍需在目标机验证启动、触摸、录屏、解码、截图颜色、双屏功耗和深睡恢复。02 的实机结果不能代替 03 验收。
