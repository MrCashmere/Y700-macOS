<!-- SPDX-License-Identifier: LicenseRef-MITNC-1.0 -->
# 10-bit 条件配对实验：真实源码寄存器路径，目标仍阻塞

**不启用 10-bit，不改 FC8 默认。** 现有 formats/gate.py 的 FC8 路径继续可用；本目录只能生成宿主测试片段与结果。没有上传、硬件连接、目标构建或镜像。

## 为什么不能简单同步两端

TurnipMetal [5a74bac](https://github.com/yzddmr6/TurnipMetal/commit/5a74bacf245355744dcac9abbd8e92332e4bd87e) 用 A2B10G10R10 存储满足条件的压缩 &BGA，保留相同 IOSurface 四字符编码与字节数。系统 [b371cdd](https://github.com/yzddmr6/onepluspad-2pro-macos/commit/b371cdd) 定义 1<<14 的 DX。FC 的 SurfacePixels 数学、Image.inc 识别、GpuFrame 的 surfaces/fence/done、私有 DPU V5 格式与 DP 的 Present/Scan 均无绑定生产者和当前面采样深度的字段。两代有相同四字符编码与可相同布局，不能用尺寸、UBWC flag、驱动版本、调用参数或可变属性猜测真实色深。

旧 8-bit 面可能跨提交、进程及显示暂存。尤其同一 IOSurface/地址内的更新可以复用资源，应该关联实际内容世代，而不是只认指针。此处仅给宿主夹具显式的对象身份、世代、生产者和编码，证据由测试创建，**不是系统可授信元数据**；拒绝跨用 101-UBWC10、110-UBWC8 及任何身份错误的压缩表面。公共源码尚无可提供此证明的生产通路，绝不把宿主 Claim 加进真实 V5/DP RPC。

## 实验的源码覆盖

- 从实际 FC 生成树的 DpuFlip.h、PanelLatch.inc 提取完整 programBase、baseMatches 和 sameTarget。宿主候选令源格式深度参与 Target 身份判定；同 UBWC 布局的 8→10 也触发格式确认。两个 VIG 的写和回读共同涵盖 DX，不修改外部缩放器/夜间模式/PCC 实现。
- 从现有 FC Dma.inc 抽取完整 stagePipe、frameLatched 与每管线源寄存器比较段、stageFrame 的 poll 条件和 pending→latched 赋值。宿主候选将深度及对象世代留在待完成状态，拒绝错世代/错深度 poll；两个 DMA 校验实际源地址、pitch、元数据、解包和格式字段。线性 RGB565/BGRA8 返回原值。没有重写 FC 的真机 DSC、SMMU、lane routing、cursor 或光色管理。
- 实际 1.1.0 Texture.mm 的 isTenBit/isOwnFormat，以及 Texture+Bytes.mm 的 tenBit/eightBit 与行循环/lambda 一同编译运行。测试每色 8-bit、10-bit 量化、alpha 2-bit、RGB 红低位映射和行填充。实际 ObjC move 用内存向量替身，不是 GPU 图像上传、读取、完整混合或压缩算法测试。
- 所有宿主提取方法文件都有显式 compile gate；不定义 Y700_FORMAT_HOST_REPLAY、或定义 KERNEL，即拒编。生成物不是可链接的目标驱动。FC 的原正式/候选输入与其他源码均不变。

## 可复现检查

    python3 -B y700_turnipmetal/v110/formats10/run.py --old /path/to/20f5184 --new /path/to/39d81f4 --system /path/to/7e6ee04 --fc /path/to/generated-fc-display --out /new/path/to/fc10-host

固定图形树和系统树、关键实际 FC 输入摘要、存储数学与上游格式位均须匹配。输出格式片段、许可、逐文件摘要清单；要求新目录，不覆盖旧 FC8。加 --require-target 会返回 3，并且**不生成候选输出目录**（没有目标证明）。

## 结果与边界

Linux GCC ASan/UBSan：407,513 条断言，其中实际颜色转换 405,504、行 stride/填充 936；36 个双管线线性/压缩 8/10 相邻变迁、同/异地址和模拟 wake。188 个缺失/不相容实验凭据拒绝，原 FC 72 次格式不匹配及 148 次身份/深度条件不匹配，显式宿主契约二者均为 **0**。还验证两种错误编译条件确实被拒绝。真机没有运行；模拟 wake 只是丢失寄存器再恢复，不是 PM/DSC 实现的验证。寄存器 IO、缩放数学与握手时序均有替身边界。

尚需真实生产者给出随实际写入和生命周期更新的格式身份，再完成 FC 全链 ABI、VIG/DMA 旧面排空与回退、GPU 混合/颜色矩阵、实际 UBWC 码流解码、截图 Decompress/色彩、睡眠/外接与物理显示验证。DP 链路 RGB8 不变；不宣告 HDR 或 10-bpc。未满足这些条件时 FC8 是唯一当前已证明的采样配对候选。

许可证：实验夹具按仓库许可；提取公开源码保留原始许可与通知，输出包括双方公开源及 FC 的许可证集合与声明。
