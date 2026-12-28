<!-- SPDX-License-Identifier: LicenseRef-MITNC-1.0 -->
# FC 1.0 源码阶段闭环 / 下一阶段准入

> 2026-12-28 独立复核：[Metal4 绑定、整树源码收据、对象平台与 FC UFS 五槽](AUDIT_20261228.md)。新增的是定向红绿证据，不是全栈或目标机验收。

本分支是隔离的 **公开源码候选 + 真实离线证据**，不是可刷镜像、不是已经完成的 Y700 1.0 全系统。上游发行 OnePlus `4c19514fc7847b5dd0d81e6828c0347e28923fb3` 配独立 TurnipMetal `ccfdb6065efaf92800ea349ca9f4d16937202f92` 与 Mesa `410402205e4a54f6b596f30afbfa48903b2a574b`。FC 基线 `7fd1e81b41c9795f7cb82776fdac843db0c66813`。现有生产26C62/TM03选择仍为默认。新候选必须通过真实目标链接之后，才可讨论升级生产；不替换 main，不生成/分发安装镜像。

## 已做、拒绝盲搬与尚欠输入

| 功能 | 实际源码与已验证的独立边界 | 不能用软件测试替代的缺口，以及为什么没有直接搬 |
|---|---|---|
| Metal/Mesa/四环 v2、SparseBind、回收、对象生命周期 | 固定 `gpu_abi.h`、`kernel/A830Rings`/页表/资源、5槽私有符号配对；正式native backend 17 shaders/43直接主函数、399 conformance；GPU 9个真实arm64e叶对象、505模型检查。完整独立AIR192用例。详见 [FEATURES](FEATURES.md) | 真实 Metal loader、正式 linked driver、共享缓存合同及XNU driver glue；当前不存在可合法匹配的目标 SDK/KC。不能把另一型号的预编译 bundle 作为 FC |
| Metal4 RT/mesh/tile/indirect/tensor | upstream原完整compiler/path、实际 FC `MetalRange.h`进入5个用户态TU；90k范围策略。RT15/AIR mesh10/tile10/commands19、native对应测试；精确逐项录入API/能力表。 | `Capabilities.mm`仍令RT来自真实 `_gpu->limits.rayTracing`；不改 motion blur/curves/CPU deserialize、mesh ICB、multi-plane tensor、stateful dynamic libraries等明确NO。上游声明本身不是FC实现，更不假称硬件全支持。 |
| OpenGL/OpenCL、WebGPU、MLX/PyTorch/llama.cpp/iOS App | 公开底层shader/compiler、native backend；正式GPU人格只描述renderer绑定。 | Apple系统框架/ML runtime/设备，独立上层软件测试未执行。iOS App Store可安装≠FC能够启动，不用系统权限或DRM改动冒充功能。 |
| 内屏、刷新率、DP/DSC | `display_candidate.py`生成实际FC DpuFlip/GOP/DP、双VIG/ShowDirty/UBWC及五槽票，保留60–165Hz、FC最高宽3840、原DpDrain；完整5独立组、DSC原3084校验及worker200/1500ms recovery。 | FC实际Panel/PHY/DSC表、目标显示框架和实机。上游5K、OnePlus 30Hz/续航指标及另一宽高不适用；144Hz host矩阵仅模型。 |
| 相机 | `camera_candidate.py`实际CameraStream CPU-owned RAW复用cache同步、AE-only保持、两全套camera/ISP真实source测试。 | 上游独立 `LensMotor.h, ErhaiCameraFocus.h, ErhaiCameraShading.h` 与原其board-header/实际CCI模块，FC没有等价公开板级焦距/校准证明，因此未启用新AF/镜头阴影表。FC既有GPIO、OTP、传感器身份与姿态保留。 |
| 触摸、笔、笔充电、物理键 | `touch_candidate.py`/真实 `Nt36536`成员，原FC五套＋新816组合；100ms遗失release、显式恢复/休眠保持；`pen_charger_candidate.py`真正的同PD pending rail drain，原14＋新2函数；实际FC按键65536。 | FC原NT36536有效协议、压力/倾角、笔实际型号、CPS8601原厂电磁/校准仍须设备；不照搬OnePlus `PenFrame.h`轴/扫描产品矩阵或其早释放 off_state 物理顺序。目标HID/IOKit须匹配SDK。 |
| 传感器、旋转、ALS | 原FC guard/pack/fixed/orient/stream C对象；`sensor_candidate.py`真实通知回调与发现提前唤醒、断线fallback、61时限案例及原4套数据模型；已有实际15 target叶对象。 | FC原 scalar STK3b6x/真实pack，不复制上游 `SensorsColour.h`/RGB CCT或其删SG_OFF/off-latch的差异，不宣称TrueTone。源发现fixture不是目标IOKit生命周期。 |
| Audio/BT/WiFi | `audio_candidate.py`真实PCM16精确舍入与六amp重探，11原套+探针；`fc_radio.py`真实H4停顿/park、LeScanPolicy；`wifi_candidate.py`实际TX复制减少与生命周期；GPR leaf/QRTR真实ARM64e。 | 真实FC amp/耳机优先/DP24bit图、射频、WCN7860原厂合法amss20.bin和平台配置；不复制未经验证的OnePlus speaker/codec拓扑、AWDL/fastcharge声明。 |
| VPU | 原FC `VideoSession`每帧可恢复Corrupt/Overflow零输出和下一帧，实际 `SpareSurfaceCredits` 有界，4原套+16514组合；旧重复current-token拒绝保持。 | 匹配Apple VideoToolbox/runtime与FC公开硬件接口/固件，真实AVC/HEVC/VP9/AV1性能与编码/视频通路尚未运行。不扩大支持范围。 |
| USB、UFS、系统电源 | 原FC Dwc3 pending-off / console cursor gap、未满ring撕裂/陈旧header拒绝与时间回退（满环modulo仅估计），双port保留；UFS延迟IRQ、queue/lease，保持原3ms尾及确认G5B×2才boost；五槽票与公共电源9个C叶对象。 | 物理USB3/DP dock/PHY、实际UFS gear/capacity、充电/热限制、可信FC reserved ADSP地图、正式KC power调用、实机；不猜硬件、厂商电流或分区。 |
| Boot/安装、安全/身份 | 本次未修改 boot、真实 auth/签名、antirollback、DRM 或key-store；从未连接设备。 | BL锁定、双系统、六SKU、9008、FU均独立设备/原厂授权问题，没有从GPU公开源码推导。原始54 NOT_RUN中40为scope排除，不自动转绿。 |

## 建立下一阶段的真实前置条件

1. 准备 [TARGET_REQUIREMENTS](TARGET_REQUIREMENTS.md) 列出的合法 Xcode 26.1 MacOSX26.1.sdk、固定iPhoneOS26.5 SDK、KDK25F84工具、26C91实际KC与配对系统/共享缓存；分别验证 SHA/身份，不混用构建号或把系统二进制提交到仓库。
2. 按[第二轮 FC 来源链](FC_CHAIN.md)先用 `--fc-source-root` 将通用与实际内外屏源码独立封存，再令 `--driver-objects-out` 消费该确切根和固定提交；全51个Metal target Objective-C++ TU仍须合法SDK真实构建。公开40个已编arm64e叶对象只是这一阶段先验。所有候选FC子树仍需实际SDK/内核项目按正确ABI链接，并核对所有生产对象，不能拿分散叶归档替代完整driver。合法目标完成之后再运行正式 `driver_contract_gate.py`（静态检查真实driver/cache，绝不加载或签名/安装）。
3. FC真实板级输入：合法可验证TB322FC原厂预留内存图/DTB、准确16GB/12GB SKU等独立profile、校准、授权本板OEM GPU/VPU/WiFi/ADSP等固件，确认FC目标内核工程；保留原6个未闭合reference，不导入另一机器备份/密钥。见 [RESIDUAL](RESIDUAL.md)。
4. 上述目标构建完成后才有资格说“1.0目标可构建”。对于 [362条设备API](coverage/metal-api-device-1.tsv)、FC相机/笔/传感器/充电/音频/射频/屏幕，必须在用户单独授权的真实设备验收；本任务离线、未连接设备，不执行这些。新上游正式发行如发生变化，应先固定新pin、比较 changed source、进行对应独立验证，不能直接把未验证开发head替换发行pin。

**结论**：本轮可独立验证的公开核心/编译器、FC针对性优化和实际公开目标叶对象均已有真实证据。当前没有可以诚实称为完整FC 1.0 target build的合法完整输入。后续工作应以这些明确准入为触发，而不是重复运行已通过纯软件项、降低校验或为了“全功能支持”填写不实结果。

## 最后完整主机回归

见 [最终分组/源摘要](coverage/final-aggregate.json)：stage21完整aggregate exit0，13核心+41外围具名suite全部ASan/UBSan0；direct WiFi/UFS/按键/Metal4/K1/haptic/media也成功。独立审查后唯一源清单变化为USB LogCursor哈希，stage22更正的完整USB两组独立退出0。其余52组的源不变。总计仍是54个具名suite覆盖，而不是56个新功能或第二次全suite执行；旧生产原样 bash check.sh 完成exit0。LSan受云环境ptrace限制没有启用。完整目标与设备门保持BLOCKED。
