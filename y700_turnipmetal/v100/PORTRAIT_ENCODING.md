<!-- SPDX-License-Identifier: LicenseRef-MITNC-1.0 -->
# 第四轮：FC 原生竖屏尺寸的视频编码

**修复了独立 1.0 源码候选中一个可重现的拒绝条件。** 相同 Y700 画面横放为 3040×1904 时，旧候选接受它；竖放为 1904×3040 时，在任何硬件编码之前就返回“不支持”。本次让 AVC、HEVC Main 和 HEVC Main10 在软件侧接受原生竖幅，也验证了输入面的像素次序。没有在平板上录制或取得实际硬件编码的码流。

## 三个位置为什么需要一起改

* [旧基线](https://github.com/MrCashmere/Y700-macOS/tree/4ee6f9913e39e420458d27e82e0a1f9f7284b5ba) 的 FC 媒体生成器从本地 `7fd1e81` 取板级视频源码。几何配置 `EncGeometry::configure`、VideoToolbox 开始编码会话的 `esta` 消息处理器、以及提交 NV12/P010 输入面的 `validEncodeSurface` 都分别硬编码了 **宽 ≤4096、高 ≤2160**。只改第一处仍无法启动竖幅会话；只改建会话则提交画面时仍遭拒。
* [正式 OnePlus 1.0 几何实现](https://github.com/yzddmr6/onepluspad-2pro-macos/blob/4c19514fc7847b5dd0d81e6828c0347e28923fb3/drivers/soc/video/VideoEncGeometry.h) 并不把长边绑定到 X 轴。直接从固定提交导出并编译原始头文件，用八组宽高分别查询 8/10 bit（16 次判断）：两种方向的内屏、DCI 4K 均可进入；其 8-bit 几何甚至接受 7680×4320。这些是**上游尺寸函数**结果，不代表 FC 板级能力。
* [FC 修改](https://github.com/MrCashmere/Y700-macOS/commit/2fe51574556b795887d1ee4582f2e2716e4b82e4)仅共享一个尺寸谓词：两边均为偶数且 ≥128，**长边 ≤4096，短边 ≤2160**。只转置现有矩形，不导入 8K 或上游 2176 短边。不能把两边都放宽至 4096，也不能在配置时把宽高互换。原几何仍用输入的真实宽高算行距、扫描行数和色度平面位置。
* 不修改格式/位深规则、原生会话生命周期、实际平面布局检查或 FC 内存上限。高分辨率 Main10 仍用两个输入槽；若特定编码模式超过原有 256 MiB 预算，布局申请照旧失败。没有改变 HEVC 解码、重排、显示旋转、固件或默认 TM03。

## 对照实测

使用同一份 [C++ 夹具](portrait-encode.inc) 测两个真实的 FC 生成版本。旧对照由对应 Git 提交内的生成器独立展开，仅插入相同测试；新候选走 [正常生成器](video_candidate.py)。用测试 transport 替代设备，**编译并调用实际 VT 会话处理实现**，而不是断言源文件里出现了某个字符串。请求 `+enc → [Main10 ProfileLevel] → esta`，处理 `Epba` 并核对回传的宽和高。对本来就超范围的输入，仍要求返回原来的不支持状态。

|判断|数量|旧候选不符|新候选不符|
|---|---:|---:|---:|
|会话尺寸和返回值（18 规格 × 3 模式）|54|12|0|
|原始编码几何（相同规格）|54|12|0|
|输入画面格式与尺寸（含 full/video range）|108|24|0|
|**合计**|**216**|**48**|**0**|

不符合的 48 项来自 **四种正常竖幅**（1080×2400、1904×3040、2160×3840、2160×4096）在多个入口的重复拒绝，**不是 48 个独立缺陷**。旧程序退出 1，新程序退出 0，均无 ASan/UBSan 诊断。旧候选实际做了 6 组主屏横幅的完整复制，新候选横竖合计 12 组（AVC8、HEVC8、HEVC10，各有 full/video range），逐字节核对 Y/UV、非对称图案和 padding；并核对 27 个有效配置的行距、UV 起点、输入槽数和布局边界。没有把旧版拒绝的画面假算为“复制失败”。

默认编码参数下，1904×3040 的三种预算如下（主机模型；一帧 RAW 字节与整个会话预算不要相加）：

|模式|每行字节|UV 起点/字节|单个 RAW 帧/字节|会话预算|
|---|---:|---:|---:|---:|
|AVC / NV12|1,920|5,836,800|8,757,248|148 MiB|
|HEVC Main / NV12|1,920|5,836,800|8,757,248|146 MiB|
|HEVC Main10 / P010|3,840|11,673,600|17,510,400|160 MiB|

## 离线复现与证据边界

在候选 repo 根目录运行，需完整 Git 历史（旧候选 `4ee6f99` 和板级 `7fd1e81`）、固定 OnePlus 与 TurnipMetal 检出、Python ≥3.12、C++17 编译器和项目原有宿主依赖。输出目录必须不存在。未连接设备，不用 Apple SDK 或二进制固件。

```sh
# 本轮 Debian x86_64 / GCC 14.2.0 宿主无 LSan 结论。
export ASAN_OPTIONS=detect_leaks=0
python3 -B y700_turnipmetal/v100/portrait_replay.py \
  --system "$SYSTEM" --out "$NEW_COMPARISON"
python3 -B -u y700_turnipmetal/lab.py --tm100 \
  --system "$SYSTEM" --turnipmetal "$TURNIP" --video-out "$NEW_VIDEO"
```

[机器结果、来源和日志摘要](coverage/portrait-encoding.json)记录正式入口的 video-bringup、video-zerocopy、video-encode、video-irq、video-spares 五组；它们不是 GitHub Actions 或真机验收。尚未验证 Apple 框架接入、目标驱动链接加载、实际屏幕录制文件、码流质量、持续帧率、功耗或录音同步；不能从本轮推断新版可以刷机、支持 8K 或已完成全部 1.0 移植。保持 [上游编码几何](https://github.com/yzddmr6/onepluspad-2pro-macos/blob/4c19514fc7847b5dd0d81e6828c0347e28923fb3/drivers/soc/video/VideoEncGeometry.h)、FC 历史源码的原作者署名与许可；不分发第三方镜像、SDK 或设备数据。
