<!-- SPDX-License-Identifier: LicenseRef-MITNC-1.0 -->
# TB322FC 1.0.1 / TurnipMetal ABI 2 源码候选

**当前入口见 [1.0.1 移植清单与构建命令](INTEGRATION_101.md)。** 下面的轮次、旧报告、性能数字与历史缺件记录对应 1.0.0，运行新代码时以 [inputs.toml](inputs.toml) 为准。

> 第五轮：[同屏切档失败后恢复上个已确认时序、精确去除失败模式](DP_MODE_RESTORE.md)，含可复现红绿测试与存疑项。

> 第二轮：[FC 完整来源链与目标入口](FC_CHAIN.md)。`bundle.py` 仅作上游 reference；FC 候选使用明确绑定完整源树、对象收据、链接输入和实际 executable 的独立门。

> 2026-12-28 独立复核：[Metal4 绑定、整树源码收据、对象平台与 FC UFS 五槽](AUDIT_20261228.md)。新增的是定向红绿证据，不是全栈或目标机验收。

本目录是 1.0.1 / TM100 的历史源码入口（`lab.py --tm100`），[主线源码版本](../../VERSION)现为 1.2.0 / TM120。原来的 v0.17.1 / 26C62 / TM03 历史镜像制作和打包匹配路径不变。这里编译成对的真实源码，使用模拟寄存器、总线和主机内存；不连接设备，不取系统镜像、固件或密钥。

1.0.0 阶段实跑的命令、逐项结论、未通过的基线及剩余阻塞见 **[验证报告](VERIFICATION.md)**；机器可读的 [结果和摘要](verification.json) 可直接比对。

**完整功能账本：** [FEATURES.md](FEATURES.md)，[每项原始失败闭环与旧生产回归](RESIDUAL.md)。

**续作：** [FC 实际显示/UFS/按钮/Metal4/目标对象第二轮报告](CONTINUATION.md)。

## 固定输入与运行

在独立目录取得公开 Git 检出；把三者分别切换到 [inputs.toml](inputs.toml) 的完整提交。需要 Python ≥3.12、Git、Bash、C11/C++23、ASan/UBSan。推荐 Clang；上游官方配方使用 PATH 里的 cc、c++。相对路径从仓库根目录计算。省略 --mesa 时不会编译真实 shader_abi.h，不计作该项通过。

    python3 -B y700_turnipmetal/v100/run.py --system ../oneplus --turnipmetal ../turnip --mesa ../mesa
    python3 -B y700_turnipmetal/v100/run.py --system ../oneplus --turnipmetal ../turnip --mesa ../mesa --stage ../fc-v100-src

--stage 仅在新目录展开固定 Git 对象，并生成 candidate.json。未跟踪的文件及工作树修改不进入候选。目录中 soc/ 只是 GPU 集成所需的系统源码切片，绝不能作为完整 OnePlus 或 Lenovo 镜像组装目录。turnipmetal/ 的编译器、后端、内核 ABI、驱动源来自同一 pin；不使用 main 替代正式 pin。已编译的旧对象不能放入候选。

## 已接入

* 在 1.0 SoC glue 的实际 include 路径放入本地 I 档案的板级表和四个固件长度/摘要（不是固件字节）。本档案只接受原记录的 SoC 639 和 FC 固件身份，不导入一加的第二个 SoC 身份或不同的 ZAP 摘要。候选使用固定 WindowServer 1536 MiB 预留。本阶段不证明其他 SKU。
* 1.0 的 GPU ABI 2、A830 四环、真实内存/调度器和稀疏映射合同成对编译。分别运行上游的 SoC 四环与独立核心模型。测到的硬件交互是模型，不是实机。
* 新的显示适配将同一 FC mode / DP / sleep 事务分发到 DISPLAY 与 EXTERNAL 两个独立槽。由于 provider 取峰值的最大值而不是相加，两路并发时必须保留旧版双扫描所需的**总**峰值；失败的 prepare 恢复两路，不能清掉 STORAGE 或 CPU 的票。代码复用本地原有锁、准备、回滚和不确定锁存策略。默认 v0.15 仍只发一个 DISPLAY 槽。
* ASan / UBSan 成对测试检验同一设备接口下的独立用途，包括 CPU/存储/两路扫描、半程失败恢复、休眠、事件、资源、页表及软件渲染队列。环境不支持 LeakSanitizer 时可独立报告，不得将此计作泄漏测试通过。

## 不能从这一步推出什么

未提供或认证配套的 Apple SDK/KDK、dyld shared cache、独立实物 GPU 固件/板级镜像；没有构建内核集合、Metal bundle 或 BOOT.BIN，也没有证明完整 Display/USB/PM 对象可在 26C62 或 26C91 互换。GPU 资源保留在真机上、显示双链路扫描、真实稀疏纹理渲染、睡眠唤醒都仍要独立评估。完整 Mesa 后端及编译器构建不由这些小型测试替代。不存在刷机/解锁/设备写入口。

历史源码出处：yzddmr6/onepluspad-2pro-macos v1.0.0、yzddmr6/TurnipMetal 正式 pin、Mesa 固定版本，原有逐文件 SPDX、LICENSE、NOTICE 随原树保留。本地适配遵循仓库的 LicenseRef-MITNC-1.0。

常用入口：`python3 -B y700_turnipmetal/lab.py --system /path/system --turnipmetal /path/turnipmetal --mesa /path/mesa`；亦可显式加 `--tm100`。只运行 `lab.py` 显示此源码帮助，不开始构建；必须显式传入固定公开源码参数。它不会进入原有的系统制作/刷机流程。加 `--backend-out NEW_DIR` 可单独编译 pin 的 Mesa/Turnip 宿主编译器、后端并实际运行 fake-kernel 集成测试，需要上游声明的 Meson/Ninja/C/C++/Python 依赖和时间；不是 Apple Metal dylib 或真机 GPU 测试。

候选的五槽投票使用独立 C 链接名，不为旧三个槽保留别名。两个方向各有成功与失败链接对照，确保不可能用候选的入口悄悄链接旧 CPU 对象。另把固定版的真实 UFS hold/release、thermal setFrequency 与 FC 显示并在同一个真实 provider 测试，并对授权等待、双路退订、CPU 槽及失败回滚独立观察。完整 kext 间可见性仍需目标 KC 链接证明。板上原有 Frame/Layout 与固定 SurfacePixels/GpuFrame 同编，包含两个横竖 raster、线性尾像素、UBWC 临界值、base/cursor、超时及空帧。

### 现成 bundle 的只读核对（不制作、不签名、不安装）

使用 `python3 -B y700_turnipmetal/v100/bundle.py --help`。需供应合法构建产生的 TurnipMetal.bundle、同次 TurnipMetal.json、未签名前的编译器文件、MacOSX26.1.sdk 的 SDKSettings.json、独立可信记录中的 manifest SHA256 和容器 image ID。上游的 compiler.identity 用**未签名**编译器和 shader_abi.h 生成，不能对打包后已签名 dylib 直接计算。校验器核对记录中的每一个文件、芯片、GPU ABI、LLVM、SDK、镜像，以及缓存 identity；不会放行额外文件或符号链接。通过只表示配对，**不表示厂商授权、代码签名、API/真机验证**，不应把自己现算的清单哈希充当来源证明。开发树使用其他芯片、不同 Metal pin、Mesa 或缓存时不混搭。

Mesa 宿主环境如已安装 SPIRV-Tools，原工具可能让 Meson 自动发现可选反汇编库，但最终静态链接没有带上它。候选把该可选项固定为 disabled；SPIR-V→NIR 的正常编译路径和 ASan/UBSan 保持开启。宿主后端与目标 macOS arm64e 编译器/Metal bundle 分开记录。

### 板级保留与边界

* USB 仅回移同一处行为：休眠请求尚在队列而 USB 线程仍醒着时，随后到达的 On 取消旧 Off。完整 FC 处理函数保留本机三参数 off、IRQ/configured、控制器借还及双口路由逻辑；测试使用 1.0 的真实函数夹具重放两种反转，不替换 OnePlus 的端口/PHY 调谐表。原始 PAN 模型可由 `bash y700_dual/test_pan.sh` 独立检查；完整 HostLoan 包装仍需要原本的 FC stock_phy.inc（不随候选提供）。
* K1 浮动键盘仍为本机实现。延迟归还焦点的回调携带代数；视图隐藏、撤权、切换原生模式或接收者结束时取消，新窗口不会被旧回调恢复。没有读取目标编辑框、不读取用户键入文本，不执行 Apple 输入法或替换为 donor K2。测试编译完整 Keyboard.m→arm64 Mach-O 可重定位对象；未运行 macOS 图形会话、未证明只读输入框交互或中文输入法可用。
* GPU 表固定的是 **Y700 基线所使用的源文件**，并不代表所有编目内容都来自 FC 实测。头文件本身注明 OPP 等历史上来自 OnePlus Android/Linux。仅 639 的 SoC ID 和四份模型级固件的长度/摘要通过源代码合同；未包含固件、未从本候选证明 FC 校准正确，更不推导 FU。
* `--stage` 成功才公布新源目录，错误 pin 不留下可被误当作结果的半成品，已有目标目录拒绝覆盖。provenance/、soc/、turnipmetal/、mesa/docs/license.rst 和独立组件 LICENSE 保存来源与条款，文件原有 SPDX/归属继续有效。勿向仓库提交 SDK、系统/设备镜像、私有调谐和签名材料。

### 五层证据不可互换

1. `lab.py --tm100 --system S --turnipmetal T --mesa M --report-dir NEW`：真实配对代码 / 真实板级调用点，模拟内存、总线及中断。子套件分别留日志及 suites.json；任一失败，整体失败。
2. 同一入口改用 `--backend-out NEW`：编译固定 Mesa / Turnip Linux 本机构建，编译 shader，运行 C++ backend-test 与 fake kernel。原工具 exit=0 或 `all passed` 不能掩盖 ASan/UBSan。
3. 同一入口改用 `--compiler-out NEW --llvm /path/to/llvm-21`：需 21.1.8 静态库、llvm-as 和 libdrm 等开源工具；构建 compiler.so 与同一 Mesa 的 lavapipe，再跑完整 AIR unittest。不是 Apple dylib。候选保留原始例程，其合法测试固定在本机软件 Vulkan。
4. 运行系统的 Objective-C driver-contract：在固定 T 从 matched 27.x 获合法共享缓存和同次链接的未剥符号 Metal driver，再单独运行 `python3 tests/driver_contract.py SHARED_CACHE_DIRECTORY METAL_DRIVER`。bundle.py 不替代该测试。
5. 26C62/26C91 的完整 kernel collection、实际系统组装及 FC/FU 设备验收独立。需要授权且版本相配的 SDK/KDK、系统与板级材料、物理设备验证；上述任一层都不能代替，不声称锁 BL/9008/双系统/多容量。

候选校正记录：原生测试曾 exit 0、自报 all passed，却产生 7 次 UBSan 诊断。构建门禁改为同时核对 exit 和 sanitizer 日志。候选 patch 固定正常情形下空 dynarray 的迭代、空 shader 的复制及非索引 draw 的有效位；fake-kernel 的普通 job 不再调用 sparse bind，真正 bind 仍完整验证。另将只为宿主服务的 Rig 所拥有的已注册调用、工作线程及全局 surface 注册在其拥有者销毁前收完；这不是设备内核修改。AIR/lavapipe 测试夹具的字节对齐显式使用无符号运算，避免 Clang 拒绝其 C++ 聚合初始化。原始失败记录不据后续单轮通过抹除。

R10 独立候选保留 FC 寄存器、限幅与停机路径：单侧故障后，已观察到启动、已正常停机且该侧无故障的对端才可保留；调谐已失效、权限变化或归因不明时从严。失败侧 499ms 仍拒绝，500ms 后仅允许**新的显式请求**，不自动重放。宿主对计时/双侧组合、时钟回退做了测试，并将完整 FC 芯片模板编为 arm64e Mach-O 未链接对象。没有私有波形，没有完整链接 pulse.cpp，没有实际马达效果或强度证据。

R05/R07/R08 的边界：FC 带宽接口拒绝 3841 和 5120 像素宽的提交，保持 3840 上限，不继承 OnePlus 的 5K60。VPU 取双方原本的 session 分配/查找与解码、编码出队函数，两实例共用 token 数值但各自只交付一次，关闭再用同槽不匹配旧 ID；未验证硬件中断到用户态整链或低延迟编码。Wi-Fi 已有的 DTIM→inactivity→PS-on 分派片段在两个 pin 字节相同，测试验证选择顺序，不重复移植；不据此宣称 AWDL/160MHz、GTK、实际固件或匹配对象可用。蓝牙把 1.0 “开始发送的 H4 帧遇到睡眠仍完整发送”用例合入 FC 现有测试，仍运行其 setup 取消、时钟票据超时及 resume 用例，不替换板级数据。

### 目标对象与音频边界

`lab.py --tm100 --system S --turnipmetal T --mesa M --objects-out NEW` 构建九个 arm64e Darwin MH_OBJECT，并用确定性归档生成 `libY700TM100Public.a`、逐文件 SHA-256 和目标参数（objects.json）；需要有 Darwin arm64e 目标的 clang、llvm-ar 与 llvm-nm，不要求 Apple 私有 SDK。只含 ArmSmmu4K 三个单元、PM4、RPMh 公共代码，不含测试桩，不是 KC、kext、Metal 插件或启动镜像。K1/haptic 的对象检查和宿主静态库均不混入这个归档。

内置音频源接口的 `play` 保持 int16_t；FC 的 `pull` 为 int16_t*，1.0 改为 void*，真实设备的样本步长协议另行约定。两个独立翻译单元分别检查真实函数指针，运行 2/4 字节 mock 缓冲区边界及既有音量回调类型，不能当成 HDMI/DP/VAD、HAL 实际交付或 24-bit 音频就绪。色温/笔/144或30Hz/LLCC 保持原基线，不发布未经 FC 证明的属性。

### FC 正常 H4 运行时（候选第二轮）

`lab.py --tm100 --system ../oneplus --turnipmetal ../turnip --radio-out NEW` 生成完整的 FC 蓝牙目录（含对应 GENI 依赖）并运行模型，原版不变。实现与上游 1.0 的已开始帧完整性原则一致，但**不**直接替换 FC 的启动取消、扫描代际/TTY 会话或板级数据：常规运行时选择只在帧启动前响应 park，完整帧仍有 1000ms 超时；启动/固件阶段仍按原规则每轮轮询检查取消。候选实际 `pump()` 调用本地 H4TxPolicy，保留未发帧与提交计数，只有成功才消耗；失败沿用 FC 原 `tearDownRadio`。宿主测试真实 FIFO 写入、首字后停顿 50µs 再恢复、不清除取消标志、永久阻塞超时、唤醒重发、旧 setup 与时钟票测试均通过。Wi-Fi DTIM 原路径同样通过。Linux ptrace 环境设 `ASAN_OPTIONS=detect_leaks=0`（LSan 不可用），其余 ASan/UBSan 仍启用。不声称目标 kext 已链接、射频、HFP 或整体睡眠已在设备验证。

### FC Metal4 本地运行时组件与验证

`lab.py --tm100 --system ../oneplus --turnipmetal ../turnip --metal4-out NEW` 将 [MetalRange.h](MetalRange.h) 接入固定的 TextureViewPool / CounterHeap / CommandBuffer4 / ComputeEncoder4 / RenderEncoder4 实际用户态驱动源码，而非声明模拟。Pool 复制先完整核对两边容量和设备身份、使用单个锁覆盖整次复制、重叠按正确顺序；计数器读/写/清空使用同一不溢出的范围判定，并阻止无效 timestamp、空范围与部分复制。ASan/UBSan 真实共享头验证 90,000 组复制、重叠、空范围、极限值与非法长度；不使用硬件、不虚报 Objective-C++ 全部已构建，后者仍要配套 SDK 和共享缓存。未改变上游公开能力声明或把“软件模型通过”当作可用的 Metal4 系统驱动，BSD 原文件头和独立来源保留。

`--objects-out` 扩展为 9 个真实 arm64e 单元：除 ArmSmmu4K 三单元、AdrenoPM4 和 Sm8750Rpmh 外新增 Sm8750AossQmp、Sm8750GpuPower、Sm8750SocInfo、Sm8750Tsens。两份新目录的归档逐字节相同，51,688 B，SHA-256 `dbb429b7750f9cd5a39d2f96af000298c169b94f8802c3a62e26cd157dbb1c60`，工具链 Clang 19.1.7。此前报告的五单元结果仍是上一阶段的历史记录。


### 第三轮 FC BLE / 音频整源入口

`--radio-out NEW` 除 H4 park 外验证 FC 原始全部8个蓝牙suite和1280个新mask、SRS字段组合；`--audio-out NEW` 编译并验证真实FC扬声器gain计算、AW88261 probe函数与原11个audio suite。完整 `--report-dir NEW` 在候选13套核心之外保留各组的实际日志与JSON。更新保持原硬件标定与安全边界。[第三轮报告](CONTINUATION.md#第三轮-fc-ble-与扬声器实际整源候选)。


### 第四轮 FC VPU

`--video-out NEW` 真实FC单坏帧恢复/RAW spare复用，包含原四套视频模型及新有界共享策略；严格token、借用、取消、fatal和STOP/CLOSE拒绝保留。[实际验证](CONTINUATION.md#第四轮-fc-vpu单坏帧恢复与-raw-spare-预算)。


### 第五轮：DP 现板 relock

完整固定 `--display-out` 入口将本地有界 relock 加到实际FC worker/bridge；严格保持当前代际、路由、拓扑与既有DSC健康/stop确认。新真实AUX D0测试和原完整DP模型整组通过；不声明物理4K/DSC性能或5K支持。[第五轮报告](CONTINUATION.md#第五轮-fc-外屏-worker稳定重新锁定不改变原-dsc分辨率)。


### 真实目标合同的合法输入

[固定 Apple SDK/KDK/部署 KC 及真实 driver-contract 入口](TARGET_REQUIREMENTS.md) 列出各自具体身份（KDK工具25F84 不等于 desktop26C91），只在提供真实授权匹配文件时运行。bundle生产内容门强制官方SDKSettings pin；独立 cache manifest 及真实arm64e链接驱动拒绝错版本/漏项，仍非动态运行或签名/启动证明。


### 旧译器完全离线重放（仅旧FC参考）

```text
# 显式可选的公共锁定依赖准备：单独目录、只获取公开依赖，不运行测试
python3 -B y700_turnipmetal/v100/reference_legacy_metal.py --translator FIXED_OLD_TRANSLATOR --cargo-home DEDICATED_CACHE --prepare-cache --out NEW_PREPARE_REPORT
# 默认严格离线：使用已预填缓存，故意为空/错归档立即拒绝
python3 -B y700_turnipmetal/v100/reference_legacy_metal.py --translator FIXED_OLD_TRANSLATOR --cargo-home DEDICATED_CACHE --icd PINNED_LAVAPIPE_JSON --icd-library PINNED_LIBVULKAN_LVP_SO --out NEW_REPLAY_REPORT
```

原12项真实旧测试已由两个严格独立离线执行闭环；资源失败原记录保留，`--lane` 只用于失败独立lane的新目录重试、不宣称另一组跑过。具体工具与ICD SHA以及原日志见 [RESIDUAL](RESIDUAL.md)。


### 公开外围目标对象（已有真实构建）

`python3 -B y700_turnipmetal/lab.py --tm100 --system S --turnipmetal T --peripheral-objects-out NEW` 编译31个固定FC真实C target叶对象，不需要Apple SDK或任何设备固件，使用Clang自带freestanding头。两次独立出产六静态库/所有对象逐字节一致，源、目标参数、原license和未链接符号详见 [收据](coverage/peripheral-target-objects.json)。与先前9个GPU公开primitive组保持独立，绝非完整kext/Metal bundle/KC。

### FC 相机 / USB 当前源

`--camera-out NEW` 完整原 FC camera 及 camera-extension-isp 候选入口：同一已完成全帧同步的CPU-owned RAW不再重复逐行invalidate，AE-only原同步保留。两套真实source模型ASan/UBSan通过；不宣称目标相机/AF或ISP实机通过。 `--usb-out NEW` 独立运行完整FC旧ring writer/settle/resume和新增长gap/时钟回退，以及真实pending-off函数，保留原授权和双port。两组实际源输出均有独立收据，正常 `--tm100` aggregate 同样选择这些候选。

### FC 触控笔丢帧与笔充电休眠竞态

`--touch-out NEW` 使用原FC Nt36536 worker内实际 accept/release/deadline 成员与原5套触控回归，针对丢失release加入100ms bounded deadline；实际FC坐标和scan/IRQ/sleep路径保留。 `--pen-charger-out NEW` 修复同一ADSP charger PD的初次非零boost尚未确认时过早ack休眠，等待原串行队列的零请求；不改变FC电路开关顺序和电压规则，不向新的PD发送旧释放。ASan/UBSan均通过；真实笔、充电器、目标kext未验。

### FC 传感器发现

`--sensor-out NEW` 仅在实际FC原guarded worker加入服务发布唤醒提前lookup，并保留原class/provider、2s/30s发现fallback及250/1000ms原安全轮询。键盘hall事件不再唤醒不读取lid的worker，真实attached/通用事件保留。原四套sensor C模型和真实生成通知函数的IOKit fixture均经过ASan/UBSan；FC标定与标量ALS不变，未知RGB、True Tone和目标kext均不宣称支持。

USB后续独立审查发现长gap未满环倒退会虚增写游标，实际旧测试6条FAIL。已修复partial size/index一致性及陈旧partial拒绝并在全新USB入口完整实测PASS。满环modulo只能估算，不宣称全部真实lap或lost-byte准确。见 [USB复验](coverage/usb-review.json)。

### 最后源代码阶段验收

[最终实际aggregate 与唯一USB后续源差异、逐组日志摘要](coverage/final-aggregate.json)；[目标构建准入与不能盲搬的逐功能矩阵](NEXT_TARGET.md)。stage21完整54组EXIT0，独立审查明确发现的USB旧回归在stage22独立修复（两组通过，源清单其余不变），保留原失败记录。原生产默认check.sh原样退出0。无目标SDK、driver-contract、可刷系统镜像或真机成功声明。
