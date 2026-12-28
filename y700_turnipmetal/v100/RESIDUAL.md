<!-- SPDX-License-Identifier: LicenseRef-MITNC-1.0 -->
# 续作失效闭环与不可替代的验证门

> 2026-12-28 独立复核：[Metal4 绑定、整树源码收据、对象平台与 FC UFS 五槽](AUDIT_20261228.md)。新增的是定向红绿证据，不是全栈或目标机验收。

最后一次固定配对 Linux `lab.py --tm100 --system /S --turnipmetal /T --mesa /M --report-dir NEW` 的13/13套和同入口的 FC Wi-Fi TX/UFS/USB/按钮/Metal4/伴随媒体模型已通过；完整 FC 显示5组以及 VPU bringup 的独立入口亦通过。此处不把原始参考结果覆盖为候选结果。

原始 453 条：386 PASS、13 FAIL、54 NOT_RUN。以下每一项都是原始独立源测试名；修正另记，原始失败历史保持。

| 原始范围/条目 | 实际错误 | 独立复验 / 下一步 |
|---|---|---|
| OnePlus `display` | Clang `DpuDsc.h` 的 `constexpr kSsmDelay` 用了运行时参数 `c.kBpc`，标准 C++ 不合法 | **修正PASS**：`reference_display_fix.py` 只变为函数内 const，计算不变。官方完整显示主机套件3084检查/0错误（67.513s），并未移植另一块屏参数 |
| FC vendored `input-buttons` | 两个音量方向断言沿用了 OnePlus；FC 固定表 RESIN 下、GPIO6 上 | **候选PASS**：`--buttons-out` 实际既有驱动、65536个 raw 输入、原 PMIC/debounce/HID 断言不减 |
| FC vendored `display` | 旧 `board-limits.py` 写死 OnePlus 3392×2400 的列表，实际 FC 1904×3040 模式列表不同 | **候选PASS**：真实 FC `--display-out` 的五组双VIG、UBWC、cursor、颜色和DP模型均过；原 vendored 用例仍FAIL，不能把改变另一型号的断言当作 FC 硬件通过 |
| FC vendored `turnip-builtin-shader-pack` | 单测 cache mock 没有现实际调用的 `hash_paths`，KeyError | **修正PASS**：`reference_fc_fixes.py` 使用真实 helper；16个主机测试全过 |
| FC vendored `turnip-error-contract` | 编译器 -Werror 报两个未使用的测试 fixture helper | **修正PASS**：仅两个 helper 标 maybe_unused，原驱动、断言和 sanitizer 不变；完整单元过 |
| FC vendored `memory-map` | 旧 PIL oracle 要求 ADSP carveout 结束 `0xa3e80000`，原 FC 表不包含该结束 | **BLOCKED**：需要可核验的该FC板实际原厂 live DTB/预留图。绝不猜地址、自动改启动内存；不能根据 v1 原表否定/确认FC |
| FC vendored `dynamic-memory` | 旧 test_live_adsp_reservation_cannot_shrink_the_firmware_window 在 outside 区间断言失败 | **BLOCKED**：同一板级预留闭环缺件。该测试原样失败，候选不改 boot memory |
| FC vendored `pr-check` | 原 vendored 子目录没有原项目 `.github/pull_request_template.md` | **BLOCKED**：缺原完整仓库模板/历史布局，不编造模板，不把本次 fork 当上游完整Git树；OnePlus原夹具已通过 |
| FC vendored `build-cache` | 临时 nested Git 测试依赖原环境，并明确缺 `firmware/vendor/erhai/WCN7860/amss20.bin` | **BLOCKED**：用户授权的原厂 WCN 私有输入与真实原工程缓存；不生成替代固件，不从上游另一机型取。OnePlus原夹具 local-only Git 后已通过 |
| FC vendored `metal-unheld-colors` | 首轮128/127为未安装 rustup/原 nightly 的环境失败 | **修正PASS**：真实原 nightly/LLVM、公用 lock 和 CPU lavapipe；资源初试 SIGKILL(137)，只调整编译并行度及 debug/incremental 后真实构建 4m48s，5个原始 tests::unheld_colors 全过/0 ignored (0.56s)，参见 JSON 逐项名称和双尝试日志摘要。新 AIR 192/192不替代此项 |
| FC vendored `metal-library-compat` | 同上 rustup 缺失 | **修正PASS**：实际旧译器的 metal2vulkan (5例) 与 metal2vulkan-air (2例) 3m48s 构建，原指定过滤器全部7个用例通过/0 ignored。日志摘要 `67a9bfa1cf818cd1b14b53fb8225c118e3194a4c6734f51919bdd3d9a7fae25f`；不把它们当新 Metal4 的能力 |
| OnePlus `linux-fdt-transplant` | 原测试包含真实 AArch64 `Checkpoint.h` 中 SMC register x0，Linux x86_64 Clang 无法编译 | **BLOCKED (ISA)**：需要原生 ARM64 host/toolchain（或能真实执行原模型的 ARM 环境），不能把安全监控入口改成假成功；其他 FDT bootargs 已过，均为纯解析，无刷机 |
| FC vendored `linux-fdt-transplant` | 同一原生 AArch64 x0 错误 | **BLOCKED (ISA)**：同上；FC bootargs 纯解析通过，未改 boot/授权 |

所以13条原始失败保持13条（其中7条有独立修正/实际正向复验），剩余6条是上表明确的板数据、原工程/私有固件、ISA门，非测试通过。

54 NOT_RUN 的细分：11 个目标 SDK、1 个实际目标 linked BUILD、1 个匹配 KC、1 个 authentic GPU ZAP MBN（上游该测试明确读取设备备份）、38 个未授权范围的 boot/identity/installer/system-image 工作流、2 个 key-store/auth 边界。绝非 PASS。合法 APFS 工具的临时文件 swap、caller-privilege (验证拒绝、无改权限)、FDT bootargs 已另实跑并计入 raw PASS，未接触实体设备或系统磁盘。

## 旧生产路径回归控制

在当前候选分支原样 **`bash check.sh` exit=0**，日志 SHA256 `1af06c187233d1e3700263775b1cf815a25d335b75648b52caef1c8434210b2`。原正常启动/系统镜像脚本、默认生产入口没有更换。另原样执行 `lab.py --tm03 --host-only`：**本分支与原7fd1e81独立 checkout 都报完全相同的 `/usr/bin/clang++` FileNotFoundError**，同一未改的 refresh.py SHA256 `89a84865795d133416ca2f7a5785d18c2eaa8997e18e67f6c036fc50d42b1cd8`。Linux 当前是隔离的 Clang 安装路径；没有篡改生产的 macOS 目标指令或隐藏该失败。真实 Mac 合法 SDK 环境仍需跑原完整 host-only 及之后的目标链接。本轮配对核心完整日志 SHA256 `8a3e46ae8202ee1d1ceaa9ab5344e6620eccc1d662cd13f1a72dc5f323e98832`。

目标 Apple SDKSettings 锁为官方 OnePlus 与FC原库一致的 `5129596158c8ed65953feb9f40eac98e74c8e4fcf5acb5629a0642f3f65663ff`（Xcode 26.1 MacOSX26.1.sdk）；三项缺失/错误身份反例已拒绝。目标需要合法 Xcode SDK、与部署 build 匹配的 KDK/KC、系统 dyld cache、完整目标 Metal driver 和原厂 FC 输入。不存在以模型通过冒充这些材料的选项。


### 严格独立默认离线复验的再次闭环

此前旧译器12项实际 direct bounded 测试全过，但复现入口原本先在线fetch，测试本体离线不等于整个默认命令离线。现拆为独立显式 `--prepare-cache` 公共依赖获取（非测试）和默认完全离线 replay；前者只在用户选择/授权时进行。固定 nightly 2026-09-05 的 Rust/Cargo/llvm-as 实际三工具SHA、FC基线patch及所有patch SHA、Cargo.lock、Debian CPU lavapipe原JSON/实际共享对象SHA（绝对路径绑定）；预置专用 `--cargo-home` 42个实际registry归档逐个核对Cargo.lock校验和，复制归档+索引到新目录，不采用原已解包源码、用户Cargo config或自动fetch。空cache与假ash归档均在导出任何源前明确拒绝、exit1；实际offline metadata PASS。

新的默认两lane尝试保留原记录：并发阶段编译 runtime 被系统SIGKILL9、Cargo101、未进入原5项测试；另一lane在同一严格入口独立真实编译3m58s并执行5+2个确切原用例，全PASS/0 ignored。随后全部其它重编译结束，使用新目录、相同固定公开源/42归档及工具、`--lane unheld-colors` 串行完整构建4m55s，实际5个原用例全部PASS/0 ignored (0.47s)。故**两次独立严格复验合计12个原用例均通过**，第一默认两组同时跑的原FAIL不字面改绿，fresh单lane仅标PASS_SINGLE_LANE。逐项名称、真实log SHA、命令、metadata、原失败、未联网闭环在 `coverage/results.json` 的 legacy_replay_strict_offline。不是本候选新 AIR/Metal4 运行时的重复计数。合成接收记录解析5个错误反例只证明严格拒绝，不计真实shader测试。

### 最后隔离候选的实际完整回归

完整 stage21 aggregate（源清单和提交见 [final-aggregate.json](coverage/final-aggregate.json)）exit0、54具名suite（13 core + 41 FC外围）ASan/UBSan诊断0及额外直接模型 PASS，随后独立审查实际找出USB未满环逆向/不一致header的新6断言失败，stage22完整修正2个USB套件另实跑PASS。两个完整候选生成摘要只有 USB LogCursor 源hash变化，其余52组不重复跑；不是对52组新代码隐瞒，也不是声称同一执行已经含该改动。旧生产最后原样 `bash check.sh` exit0；仅合成旧fixture、非实机或真实系统镜像。LSan未启用；原TM03 host-only一致的云clang路径缺陷、13原始失败(7修正/6阻塞)、54原始未执行、362设备API保持各自状态。
