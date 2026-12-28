<!-- SPDX-License-Identifier: LicenseRef-MITNC-1.0 -->
# Y700 FC · 1.0 关系与验证（2026-12-28）

> 2026-12-28 独立复核：[Metal4 绑定、整树源码收据、对象平台与 FC UFS 五槽](AUDIT_20261228.md)。新增的是定向红绿证据，不是全栈或目标机验收。

**结论：可提交、可独立构建的公开源码候选，不是可刷系统。** 以本仓 `7fd1e81` 为基线，上游 OnePlus 系统 `4c19514` 锁定独立 TurnipMetal `ccfdb606`，后者锁定 Mesa `41040220`。没有改 main、release/tag、26C62/TM03 默认组装、授权、签名或防回滚策略。开发主线的另一个 commit 不是正式 pin。所有 SHA 的完整值、二进制长度/摘要与测试结果见 [verification.json](verification.json)，本分支只提交源码、测试和证据索引。

## 五层证据

下面 `lab` 是 `python3 -B y700_turnipmetal/lab.py --tm100 --system /S --turnipmetal /T --mesa /M`，各路径均是独立仓库的固定 commit，新输出目录不得预先存在。Linux 宿主 Debian 13、clang 19.1.7；AIR 用 LLVM 21.1.8 汇编器和静态库。测试用本机内存/时钟/寄存器模型或软件 Vulkan，不与设备通信。

| 层 | 命令 / 输入 | 实际结果 | 绝不能据此声称 |
|---|---|---|---|
| ① FC/SoC/TM | `lab --report-dir NEW` | 固定 ABI v2、四环/稀疏绑定及逐模块 host suite；另有五槽、FC USB、屏幕、输入法、视频回执、BT/Wi-Fi、音频等定向测试。固定配对的 13/13 套全部通过（exit 0，sanitizer 报告行 0）：399 个 conformance shader 均无问题，SM8750 电源 505 项检查。JSON 按套件独立列出。 | GPU 完成真实渲染、屏幕点亮或实际充电/带宽 |
| ② native 后端 | `lab --backend-out NEW` | 原生编译 Mesa/libturnip.a、libadreno.a、compile-shaders、backend-test；17 个 shader 产物，fake-kernel backend **PASS**，exit 0、sanitizer 0。完整日志有 10 行 autotune BO 分配消息，不夸作真机性能。 | macOS arm64e Metal bundle、App Store iOS App、真实 GPU |
| ③ AIR / lavapipe | `lab --compiler-out NEW --llvm /prefix/llvm-21` | 从源编译 compiler.so 与 gpu.so，执行固定 T 的 `python3 -m unittest discover -s tests/compiler`，**192/192，94.653 s**。不是只检查头文件或只运行软件 SDK 的一个示例。 | Apple 自带的 Metal 编译服务已运行或 I/O 已验证 |
| ④ 目标 driver contract | T 目录下 `python3 tests/driver_contract.py SHARED_CACHE_DIRECTORY METAL_DRIVER` | **BLOCKED**。需要部署版本匹配、合法取得的 macOS 系统共享缓存和本次链接的未剥离 Metal 驱动；本机未提供。 | `bundle.py` 的 14 个合成反例不能替代协议、类型和符号检查 |
| ⑤ 目标 KC / 设备 | `lab --objects-out NEW` 是此层的**部分**准备 | 5 个真实 arm64e MH_OBJECT、确定性静态库 31,728 B；二次独立干净构建逐字节同一。没有完整目标驱动/KC/系统镜像，没碰真机。 | 26C91 已升级、FC/FU 已启动、六 SKU、锁 BL、9008 或双系统 |

**为何曾经“绿”又查出红灯：** 不带本地修复的 backend-test 打印 all passed、退出 0，但 UBSan 实报 7 次。现在同时核对退出码与 ASan/UBSan，并保留每条 lane 的日志；修正普通非 bind 作业分派、空数组/空程序与非索引绘制默认状态，不跳过 shader 或缩小测试集合。宿主 rig 曾出现栈生命周期错误；在该 owner 仍有效时释放注册的 surface 并结束 host 调用。独立 AIR 初次固守 Clang 的标准 C++ 检查时，compiler.so 可链接、gpu.so 窄化报错；固定无符号字节对齐后重建。旧版本的失败不因新版通过而抹掉。ASan/UBSan 并非 LeakSanitizer，本次不声称通过泄漏检查。

## 路线图关闭程度

| 项目 | 已做 / 未做 |
|---|---|
| R00 | exact 基线 [GitHub run](https://github.com/MrCashmere/Y700-macOS/actions/runs/52120009431) 最终 failure；其归档 job log 无法读取，不推测执行数。候选有可复制本地命令及实际分项结果，不把本地绿等同于远端主线 CI 已修。 |
| R01–R03 | 配对系统 / kernel / 四环 / sparse / 平台契约；FC SoC 白名单及固件**摘要头文件**保留，1536 MiB 配置。三槽/五槽两个方向的旧对象链接均拒；FC 双扫描、UFS hold/release、CPU 两簇用真实源码在同一 provider 上验回退。硬件 cache maintenance、实时退休、功耗、存储速度仍未测。 |
| R04 | ABI、shader/cache 身份及整个公开软件编译器已验证。只读 bundle gate 要求独立可信 manifest 摘要、SDKSettings、不可变构建容器 ID、签名前编译器和完整 bundle，不能宣称系统签名验证或目标 Metal 已构建。 |
| R05–R06 | 保留本机双 VIG、ShowDirty、UBWC、60–165 Hz、DP drain 与上限 3840，不导入 5K60。实际 FC USB 待休眠请求在 On 时撤销；保持原有分口、IRQ/配置及控制器所有权。PAN、DP 重放、供电源/取消测试通过；完整 HostLoan 准备还依赖经验证的原始 stock_phy.inc。 |
| R07–R08 | 两个真实 session 查找和解码/编码出队层对同 token 的两份回执各交付一次，过期 ID 在重用槽被拒；不宣称完整中断链或低延迟编码。FC/1.0 的 DTIM 分派已等价，不重写，BT 保留原 FC 测试并补发送与睡眠重叠。没有移植 GTK/BA/AWDL/160MHz 的设备专属能力。 |
| R09–R10 | K1 焦点/取消、旧回调隔离及完整 Objective-C 目标对象；没读系统编辑框、没改 K2 或替换系统 IME。FC 双马达受限重试，在 499/500 ms 处验边界，保留可信健康侧；完整芯片模板可编为 arm64e 对象，完整 pulse.cpp、原波形及设备验证未做。 |
| R11–R12 | 对照双方真实 PCM 回调，保留 FC 板路由。HAL 真机、色温/笔协议、相机、144/30Hz、LLCC 不凭上游型号解锁。目标 SDK/KDK、系统/板级合法输入及适配后的完整对象链未齐；FC 真实固件/标定、FU 和各容量、BL/dual-system 需分别独立验证。 |

回退是留在原 main/TM03，或不选择这个实验命令；候选分支没有刷写入口。不应把真实的目标对象、Linux 静态库或候选源码树当成 9008 安装包。


后续新增严格正式 `driver_contract_gate.py` 只读入口见 [TARGET_REQUIREMENTS.md](TARGET_REQUIREMENTS.md)。生产 bundle SDK pin拒绝内部一致的假26.1、可信cache清单10个synthetic拒绝；这是合成前置检查，不是目标静态或动态ABI执行。真实授权 SDK / 26C91 cache / 实际完成链接的driver缺失，第四层仍BLOCKED。
