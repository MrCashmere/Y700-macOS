<!-- SPDX-License-Identifier: LicenseRef-MITNC-1.0 -->
# FC8 源码配对与 10-bit 混配拒绝

**可以选：**保留上游 1.1 开发期的其他用户态代码及 FC 的 Metal 4 范围/绑定/描述符和 memoryless 池，导出与现有 FC 双输出采样匹配的 **8-bit** 压缩面生产者源码。**不可选：**未经配对的 1.1.0 默认压缩面 10-bit 生产者。工具不会打开硬件功能、替换系统安装包或生成目标二进制。

## 为什么同样的表面会错

[图形提交 5a74bac](https://github.com/yzddmr6/TurnipMetal/commit/5a74bacf245355744dcac9abbd8e92332e4bd87e) 保留 IOSurface 四字符编码及字节数，却改变采样表示。原生产者接受 BGRA8 UNORM/sRGB 的压缩 `&BGA`；新 `Texture.mm` 将满足 UBWC 条件的 BGRA8 UNORM 描述符绑定为 A2B10G10R10。sRGB 并非等价；线性 BGRA8 和其他 FourCC 也不是同一输入。

FC `panel/DpuFlip.h::programBase` 的两条 VIG 对压缩基面写布局字段，但未选择 10-bit DX。[系统提交 b371cdd](https://github.com/yzddmr6/onepluspad-2pro-macos/commit/b371cdd) 的表达式用作匹配生产者的正对照。FC 外显不走内屏那一行：`Dma.inc::stagePipe` 单独写入 DMA0/DMA1，随后又独立构造 `SRC_FORMAT` 的回读期望。**两次一致也可同时解释错数据**。`DpExternalModes.h` 仅选 RGB8 链路。内部混合精度、正确解码 UBWC、最终链路位深和 HDR 是不同问题。

## 两种使用方式

在仓库根目录执行（Python 3.12+、Git、C++20 主机编译器；不需要设备、SDK 或镜像）：

```sh
python3 -B y700_turnipmetal/v110/formats/gate.py \
  --graphics101 /path/to/TurnipMetal-20f5184 \
  --graphics110 /path/to/TurnipMetal-39d81f4 \
  --system110 /path/to/onepluspad-7e6ee04 \
  --fc /path/to/generated-fc-display
```

FC 输入由本分支 TM110 display 入口生成。上述命令仅检查，完成后退出 0、输出 `BLOCKED_10BIT_SOURCE_PAIR`；加 `--require-compatible` 会退出 **3**。本结论不能解读为支持 10-bit。

需要可消费的 FC8 源码时，在同一条命令后加 `--emit-fc8 /path/to/new-producer --require-compatible`。四项宿主验证通过后才发布该目录和 `fc-surface-pair.json`，状态 `MATCHED_FC8_SOURCE_PAIR`（仅表示源码层的此项采样契约匹配）。含 **166 个普通源/许可/测试文件**及独立的配对清单；每个文件均有 SHA-256。目录须是所有输入外的新路径。输入检出修改、关键 FC 源码未知、已有输出或任一验证失败均报错。临时生成目录与最终输出在同一文件系统，成功才改名。

选择器核对正式图形树的实际提交关系：`1742d13b` → `ade33df5`（异步 present，4 路径）→ `5a74bacf`（10-bit，15 路径）→ `39d81f48`（仅变更日志/版本）。导出两个尚未配对的提交**之前的整套用户态驱动树**和接口/对应测试，不做单点 VkFormat 或 DX 修改；重新施加 FC 的 memoryless 与 Metal4 层。默认不会自动引入异步完成行为。该对象不是完整的上游 1.1.0 发布物，也不是保证与任意着色器编译器、内核或共享缓存都能互操作。

## 实验与边界

- 编译真实新旧/选定 `Texture.mm` 的格式谓词、FC 的 `classify/surfacePixels`、内屏寄存器表达式、**完整**外显 `stagePipe`（寄存器/外部硬件调用以宿主替身替换），并独立提取实际后续回读表达式；用上游新内屏表达式作正例。抽取前核对精确提交和关键生成文件摘要。
- 5 个宽 × 5 个高，含 1904×3040，交叉新旧帧布局、RGB565/BGRA8 线性回退、两条管线基址：400 个组合、2,663 条断言。200 个压缩输入对新生产者在内屏、外显各有 200 个位深不匹配；选定导出生产者在两个路由均为 **0**。其余线性输入不引入 DX。这是合成输入，不能写成 25 个可用时序；内屏初始格式设为正常 8-bit，不代表未知出厂寄存器。
- 对**导出文件**重跑 FC Metal4 范围 90,000 组合、绑定 53、描述符 1,784（80 个同一性，无别名复制），并重编运行 memoryless 池行为测试。此层不编译 Apple 整体 ObjC++ 框架或 GPU 后端，也没有解码实际压缩帧。
- 后续真正启用 10-bit 前，需一个明确生产者版本/采样契约，禁止把已有 8-bit 面按 10-bit 解释；同时覆盖两条 VIG、两条 DMA 的读写、还原线性/热插拔、通道顺序、透明、sRGB、PCC/截图和外显。异步交接/完成顺序另验。对目标编译、实机、六 SKU、DP 10-bpc 与 HDR 均不作声明。
- 许可证：本目录脚手架按仓库许可。验证从固定公开源和 FC 摘取的片段保留原许可；导出包含上游 LICENSE/LICENSES/NOTICE 以及 FC 的 LICENSE-FC/NOTICE-FC。
