<!-- SPDX-License-Identifier: LicenseRef-MITNC-1.0 -->
# TB322FC · TM03 内屏全屏放大

## 现象和原因

横屏使用较大文字时，设置侧栏快速往返滚动可见蓝色选中条和文字分段错位。重点复现逻辑 1216 × 762、竖向源画布 1524 × 2432、物理面板 1904 × 3040。原生 1520 × 952 逻辑档作为对照。

在原有构建中，[板级检查](../y700_display/board.cpp) 要求 VIG0 和 VIG1 两路，而 I 版翻转引擎只有四路才初始化 QSEED。合规的非原生线性帧被拒为 Size，6096 字节紧排行还会更早被拒为 Stride。连续回退时，六个工作线程直接把缩放行写进可见的启动帧缓冲。等待所有工作线程结束只能约束交换完成，不能阻止扫描同时读取新旧区域。横屏旋转会把原生行分界变成竖向分界。外拍的曝光和扫描相位也会影响观感，单凭重影无法识别当时的硬件路径。

## 修复范围

- [panel.py](panel.py) 仅在 TM03 内屏沿用已核对的 CTL0、VIG0/1、双 DSI 和 952 × 3040 输出几何。两路均须读到 QSEED4 版本 0x3004、缩放初始关闭且布局与启动快照一致。缩放不可用时保留原生翻转能力。I、TM02 和 DP 没有启用新的缩放策略。
- [Layout.h](Layout.h) 与 [Wait.inc](Wait.inc) 约束整源、零起点、全屏目标和 GPU 完成条件。源宽必须为偶数，每个方向最多放大两倍。排除缩小、裁切和超出原生取数预算的请求。预算给水平接缝左右各留六个像素，压缩帧还计入标志区和分配填充。没有增加时钟或带宽请求。
- 线性 BGRA 保留原行距、偏移及长度检查。仅对合格放大帧接受恰为宽度 × 4 且按 16 字节对齐的紧排行距。1524 像素的 6096 和 6144 两种行距都按真实值传递，6112 这类非紧排且未按 64 字节对齐的行距仍被拒绝。Linux 的 [线性平面计算](https://github.com/torvalds/linux/blob/master/drivers/gpu/drm/msm/disp/dpu1/dpu_formats.c#L63-L118) 以宽度乘像素字节数为交错 RGB 下限，[显示平面检查](https://github.com/torvalds/linux/blob/master/drivers/gpu/drm/msm/disp/dpu1/dpu_plane.c#L147-L171) 在垂直缩小时增加时钟需求。这些是实现参照，6096 字节行距及最高刷新率仍须实机确认。
- 单平面 AGX 的存储布局由固定上游的 SurfacePixels 判定。1524 × 2432 UBWC 使用 128 字节标志行、77,824 字节标志区、6144 字节像素行、15,020,032 字节总长。只在确认 GPU 完成后提交。拒绝、超时或解码失败均不得将压缩字节按线性 BGRA 复制。缩放 UBWC 的 gop-shot 诊断仍受原生布局限制，会拒绝读取。
- [固定 v0.15 源](https://github.com/yzddmr6/onepluspad-2pro-macos/tree/c5dee36fa8637bc6b558168fc0609f5ae8750547/drivers/soc/display) 提供 DpuScale.h 和系数表。1524 列被分为 762 + 762，每路向中线补取 6 列。两侧水平步进均为 0x199d0a，初相分别为 0x1d0e85、0x1d0bb5。两路在一次 CTL0 flush 中锁存。几何变化和迟到锁存通过 [PanelScale.h](PanelScale.h) 再确认稳定配置，同尺寸普通换帧跳过重复检查。
- PowerKit panel/full 深度 3 休眠前验证快照，唤醒时在首次 CTL 提交前恢复两路各 33 个系数。稳定几何读回不符时保持暂停。系数存储和切表命令不作为可稳定读回的寄存器。

## 离线验证

按 [主机构建说明](README.md#仅用公开源码复验) 准备两份固定源码。在仓库根目录执行下列命令。只运行主机模型，不连接设备。

```sh
python3 -Bu y700_turnipmetal/lab.py --tm03 --host-only
python3 -Bu y700_ci/models.py cold03
python3 -Bu y700_ci/models.py cold144
python3 -Bu y700_turnipmetal/lab.py --host-only
```

[双 VIG 用例](test_scale_panel.inc) 检查相位、取样边界、行距、标志区、双路共同锁存、原生与压缩交替、错误几何、单侧丢写和回退。[GOP 用例](test_scale_gop.inc) 运行生成的 waitFrame、runJob 和 dpuFlip，从第一次 GPU 超时推进 31 个刷新周期，检查已显示帧不会再次切回启动缓冲。[冷恢复用例](../y700_powerkit/test_repeated.inc) 分别检查两种时钟来源、错误快照、静默丢写、系数上传失败和正常恢复。

## 同机验收

1. 记录版本、屏幕方向、逻辑分辨率、实际源宽高、格式、行距和刷新率。对照原生档与较大文字档，固定窗口位置、亮度和滚动速度，正反向分别复测。先看 Y700QseedScaleReady，再看运行计数。
2. 对每轮取差值。合格的较大文字帧应看到 frames-dpu-scaled 和 frames-flipped 增长，hardware-scale-refusals 与 frames-copied 不应再随每帧增长。同时核对 frames-unfinished、sm8750-dpu-latch-timeouts、sm8750-dpu-underruns。拒绝按尝试计，显示按内容代次计，不能直接相减。
3. 覆盖 60、90、120、165 Hz，144 Hz 只在对应候选单独验收。检查切原生再切回、移动和隐藏光标、同屏静止、取消休眠、冷唤醒首帧与接坞。源画面和外拍同时对照。若仍有可重复错层，或计数仍以连续复制为主，保留该轮数据，不判通过。
