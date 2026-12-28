<!-- SPDX-License-Identifier: LicenseRef-MITNC-1.0 -->
# FC 1.0 持续适配 · 第二轮验证

正式基准仍为 OnePlus 1.0.0 `4c19514fc7847b5dd0d81e6828c0347e28923fb3`、其正式 TurnipMetal `ccfdb6065efaf92800ea349ca9f4d16937202f92`、Mesa `410402205e4a54f6b596f30afbfa48903b2a574b`。重新查询上游时独立项目开发头为 `49d06f611eed34d90c8dc7c4fb2e54381579f38f`，不是发行 pin。旧 [五层验收结果](VERIFICATION.md) 是历史基线，下面是独立续作，不能把两份结果重复加总当实机验收。上下游 BSD/MIT 原文件许可与 NOTICE 均保留；本地新增策略、核验和工具遵循本仓许可，不将上游代码改称独立原创。

下面 `lab` 指 `python3 -B y700_turnipmetal/lab.py --tm100 --system /S --turnipmetal /T --mesa /M`。所有输出路径必须是全新目录。

| 功能 | 实际候选实施 | 已实跑结果 | 尚未覆盖 |
|---|---|---|---|
| FC 蓝牙 | `--radio-out NEW`，全量 FC 源目录的 `pump()` 和 `BtBringup.h` 迁移本地 H4TxPolicy | FIFO 阻塞、已发首字后 50µs 停顿、1000ms 硬超时、park 保留/重试、原 setup 可取消、时钟票与 Wi-Fi DTIM，ASan/UBSan 通过 | HFP、射频、真机休眠、目标 kext |
| Metal4 | `--metal4-out NEW`，真实 ViewPool、CounterHeap、三种 timestamp 调用进本地共享范围组件 | 90,000 组 overlap/copy、overflow、空区间、非法区间通过；默认能力声明没有改为乐观 YES | 全部 API 仍需 SDK、driver contract 和真实 Metal 运行 |
| GPU 目标对象 | `--objects-out NEW` | 九个真实 arm64e MH_OBJECT：三 ArmSmmu4K、AdrenoPM4、AossQmp、GpuPower、Rpmh、SocInfo、Tsens；两份新目录同一 51,688 B SHA256 `dbb429b7750f9cd5a39d2f96af000298c169b94f8802c3a62e26cd157dbb1c60` | 不是完整 kext，缺 Apple headers、目标平台链接、FC 固件 |
| 内屏/DP | `--display-out NEW --legacy /L --elden /E`，完整 FC DpuFlip / GOP / DP source stage；实际 DpuFlip 选择五槽符号 | panel、dp、cursor、color、bands 五组均 PASS（退出0，ASan/UBSan诊断0）；保留双 VIG、UBWC、ShowDirty、60–165Hz、DP 3840 上限、先停后 drain、SMMU、DSC、跨失败回滚。旧 GPU Frame/SurfacePixels 与 1.0 精确同一且四个 IOSurface 声明同一。 | CoreFoundation/IOKit 人格读回 fixture 需合法 macOS SDK/runtime；144Hz 的模型并非默认档或硬件实测。未取得完整 FC PHY 材料。 |
| UFS | `--storage-out NEW`，实际 FC UfsAsyncQueue / NativeUfs 源码，先收已完成 doorbell 再恢复，重试位图与 noinline，原 FC 的 empty-hint 变为候选实装。保持 FC 3ms sparse tail；只在现有链路快照证明 HS-G5 B×2 后发该 profile 的 storage 带宽/CPU boost，未知不发。 | 原 suite + 3 个延迟IRQ回归、原 FC 回调复用/四线程/锁计数，128×1对应128次锁、128×16对应2048次锁；lease 获取/缺件/释放/异常模式通过。 | 完整 XNU+GPU+thermal/NativeUfs 目标链接；FC 实际 gear/IOPS/能耗未测。 |
| 物理键 | `--buttons-out NEW`，固定 FC input board + 原驱动 | FC 原参考测试两处反用了 OnePlus 音量方向。固定表核对 RESIN=下、GPIO6=上，纠正模型并穷举65,536种原始采样；旧去抖/PMIC/HID断言全部保留并通过。 | 真机键行为与休眠唤醒 |
| 全目标 Metal/Metal4 对象 | `--driver-objects-out NEW --sdk /authorized/MacOSX26.1.sdk --sdk-settings-sha256 SHA256 --target-clang /llvm21/bin/clang++` | 51个实际 `driver/**/*.mm` TU 的严格编译入口，目标 arm64e、Clang21.1.8、固定 Mesa Vulkan includes、实际依赖逐摘要、真实 Mach-O 类型、逐单元失败报告。缺失/错 SDK、错摘要3种反例拒绝。 | 本机无合法匹配 SDK；未跑目标 Objective-C++ 编译，未链接 driver/bundle。公开 LLVM 构建不是 Apple SDK。 |
| 核心 | `--report-dir NEW` | 云重连后重新取得公开依赖，用 Clang19.1.7 重跑13/13（exit0，sanitizer0）；其余全部定向检查也通过。 | 未通过真实设备、泄漏检查（ptrace 禁止 LSan）、SDK/KC/FC OEM 授权和设备启动。 |

### 完整的显示与上游对照边界

`/L` 是 v0.15.0 `c5dee36fa8637bc6b558168fc0609f5ae8750547`，只给**原 FC 显示算法**的固定源码；`/E` 是 `chenyuhao0628/legion-y700-gen4-macos@7852d821cf7c3cbd8ce0e70f8d89fdf22c5aaf76`，原 board/gop SHA 校验继续启用；没有从另一型号直接移植面板。Linux x86_64 测试的私有 RAM MMIO fixture 使用真实主机最强序列栅栏，ARM 生产 DSB SY 未动。初次运行暴露的 printf ABI、缺 <cstring>、ARM 指令、macOS SDK 依赖及缺 mformat 分别修正或记录阻塞；不去掉断言、Werror、ASan/UBSan。

参考对照命令：`python3 -B y700_turnipmetal/v100/reference.py --system /S --out NEW --jobs 3`。程序独立记录 **217 个 OnePlus + 236 个 FC vendored 的条目**，不是 453 个已移植功能；只执行明确审核的纯软件模拟套件。第一轮 PASS171、FAIL2；第二轮补键盘、笔、背光、充电状态、ADSP、CPU/深睡/LLCC，以及重跑已安装 mtools 的 sensor core：PASS47、FAIL0。两轮合计不同条目 PASS217；原 FC input-buttons 基线1失败（上表单独候选验65,536样本成功），NOT_RUN235。所有其余条目均另列状态，不将原版参考测试冒充候选验证。此处不运行启动授权、签名、安全机制或连接设备的测试。后续功能矩阵会独立记录每个源测试、Metal API case 和具体层次。

目标 driver-contract 必须读取合法匹配的系统 shared cache 和此次链接的未裁剪 Metal 驱动；完整 26C62/26C91 的目标 KC、FC OEM 合法输入与实际设备仍缺。保留既有主线默认、无实体设备操作、没有 9008/发布镜像；不得声称完成全部真实功能。

### 第三轮已落实的 FC 运行时

- `--wifi-out NEW`：在**实际** FC `sm8750_wifi_net_send_mbuf` 中实装本仓原 A/B TX 优化，头部完全位于第一段时借只读 view，否则按原方式复制；真实 `offerFrame` / 用户 gate / classifier / payload copy 完全不改。ASan/UBSan 5041 对实际源码调用全部通过。1500B 连续帧的 copy 调用 2→1、复制字节 1522→1500；原测试会销毁 caller mbuf 再验 queue、检查截断链、校验既有过滤、控制槽、压力和重试。不声称已提高实机吞吐。
- `--video-out NEW`：固定完整 FC VPU 树上的 `VideoSession.h` 缩减生产流不必要的 phase/STOP/CLOSE/release 成功日志，保持资格专用日志、FC 既有 OPB/output START 证明、first-error 诊断、二进制 history、所有权和错误处理。真实原 VPU bringup 模型加正常流/资格流/首错验证，exit0、sanitizer0。**不**顺手复制上游损坏帧/overflow 的“继续送零输出”语义：该项与 VT spare surfaces、token/错误回执完全成对，原 FC 的 heldReply/cleanupPlan 是不同且重要的合同；未完成这一整组之前保留 FC 原失败语义。
- 新一轮 `reference.py` 对照在完全独立的旧 Mesa `5595ee94083734fd7d065b17fe5495110f9cbfe1` 与旧 translator `46e7cc96a284150bdf19b4a6a7890b0a8bc0ef71` 上可选执行安全纯软件参考，并显式拒绝错 pin。正式新 Mesa 仍为 `41040220`。不能把 FC 旧 Apple Metal SPI 参考测试当新驱动支持结果。


## 第三轮 FC BLE 与扬声器（实际整源候选）

固定 FC 基线中已经有第二次电源开启的 `0xfe29` 与 feature37 抑制，以及 tty owner 分离；不替换成另一型号的会话重置或 SCO 线路。实际 shim 只增加 LE Connection Update Complete 在订阅连接完成事件时保留（睡眠掩码 0x61a7b→0x61a7f），修正 SRS 04/39 多核参数共用重复过滤位[3]而非 priority[13]。本地 LeScanPolicy.h 接入原驱动函数，256 掩码及1024独立字段组合，8/8完整原 FC Bluetooth 测试/0 sanitizer。现有 park、重启、RX/TX代际、命令credit 和 HFP命令保持。任何真实射频或外围设备仍未验证。

现有 FC 扬声器 -60..0dB 原 Q15 表和最大增益完全保留，实际 OutputVolume.h 用有界对称 nearest PCM16 舍入、异常增益静音/限制到unity，HAL transfer metadata 采用原上游5（真实用户界面仍待验证）。AW88261.cpp 真实六路 probe 新 epoch 先清 stale count，避免重复成功后索引超界。不改 OEM 标定/放大器电流/温控/耳机优先或音频权限。实际 6,750,555 断言、其中6,619,136 音量×PCM16和131,072极端gain组合；实际 probe 函数体对299失败位置/先前状态及299立即重试，mock I2C/MMIO 边界；11个原 audio-* suite、probe模型均PASS。目标音频 kext、实际扬声器与24bit DP仍未构建或在设备验证。

`lab.py --tm100 --system ../oneplus --turnipmetal ../turnip --audio-out NEW` 为独立新音频入口；`--radio-out NEW` 现在执行所有8套真实候选Bluetooth源。正常 `--tm100 --report-dir NEW` 除原13个配对核心外，新增实际候选的完整 Bluetooth/audio/FC VPU bringup；每组原始日志、JSON留在 report 下。全量复验13/13套+独立组件PASS，sanitizer 0。详见 `coverage/results.json` 的 additional_fc_radio_audio，不把这些测试计入原始453参考统计或实体设备验证。


## 第四轮 FC VPU：单坏帧恢复与 RAW spare 预算

真实 FC 已有流 ledger/回执/借用；固定 OnePlus 1.0 的 HFI data-corrupt (0x06000002) 与 overflow (0x06000004) 仅影响对应图片。把实际 VideoSession 的这一语义接入原 FC：必须原 RAW 未 readonly、token属于同一已接受输入、输出credit未满、无fatal，才完成零图像 RAW；用户态原 no-output 路径保留借用释放/回执，下一帧正常。未知 token、readonly、fatal、取消、未确认关闭保留原拒绝。实际 recoverSession 清理在 sessionRecoverable确认后消耗已留证的 stale routedError，再正常STOP/CLOSE。FC第一错误/OPB诊断保留。

实际 VT Host 调用本地 SpareSurfaceCredits，已成功请求而未产生图像的 spare RAW 受64槽硬上限；非图块/非显式no-output帧消耗一枚，不重复申请；关闭清空。FC 原先明确禁止为current token重复Dbuf的 fallback 不改，不以通用上游另一owner的计数替代本地。既没有改目标wire ABI/IOSurface权限，也没有引入无界计数。

`--video-out NEW` 完整执行本地实际 source 的 video-bringup、video-zerocopy（包含真实旧 stream、session、VT合同诸程序）、video-encode、video-irq 和本地 16,514 组合的共享spare策略，5/5套PASS、ASan/UBSan0。对完全相同的实际变更文件，独立以正式HFI info flag 2 和真实 shutdown(true,true) 回收入口再编译 stream_host，corrupt/overflow/下一帧/错误身份/只读/fatal/route cleanup均过，日志摘要见JSON。现有完整正常 `--tm100` 路径也执行此组。目标完整Sm8750Video kext、VideoToolbox/实际硬解、物理RAW或DP输出仍须匹配Apple输入和实机验证，不声明其它上游重启/encoder优化完成。


## 第五轮 FC 外屏 worker：稳定重新锁定，不改变原 DSC/分辨率

上游 1.0 的 dock IRQ 瞬断容错适合借鉴，但 FC 已有完整 `DpDrain`、sink epoch、扫屏/DSC 所有权的 fail-closed 边界。实际新候选在 `Sm8750DpBridge::healthyIrq` 接入本地 `DpRelock.h`，通过真实 DpHotplug 的 AUX 状态读取；每100ms worker sleep，而非忙等。sink尚在但未锁定上限200ms，暂时无答/无sink上限1500ms；每次读前/后/睡眠后重新检查当前路由和epoch，原调用stop前再次校验epoch。多sink或下游变化即时转原确认drain和重建，不能把另一个屏当作原屏。锁定恢复后继续原FEC/decoder健康核验。原FC QHD240 DSC 1.2 fixed PPS/DCE/源packetizer、双VIG/UBWC、4K（宽≤3840）约束保持。不启用新动态5K模式或采用OnePlus的不完全停止处理。

初次实际完整新显示测试的 DP lane 已执行原FC外屏/DSC/UBWC/stop等模型，并在新增D0缺include而失败；原panel/cursor/color/bands四套通过。修齐原实际 include 链后，D0原默认模式 oracle 与FC既有safe-raster＋CTA合成目录不同：先保留原断言失败，再观察真实四项（1920×1080 148.5MHz、2560×1440 241.5、3840×2160 297、1920×1080 297MHz），改为精确四模式尺寸、顺序和时钟（不是允许任意模式）。新D0完整测试及relock边界均过。最终由新源码重新生成独立干净display stage，只复验DP全lane，包括原FC完整DSC/UBWC/drain/worker双配置、D0/D1/D2/D6与实际AUX transient恢复，exit0/sanitizer0，15.227s。前四套和AppleCF/IOKit未运行边界保留原实证。真实外接屏、FEC、物理功耗仍 DEVICE_PENDING。


## 后续目标叶对象：公开 FC 外围，保留上游共有源与现板差异

实际两次全新公开Git导出+arm64e机器码构建，Clang19.1.7 `-nostdinc`（独立清除系统CPATH/SDKROOT，只用自身标准头）、`-ffreestanding -mkernel -ffixed-x18`。31/31个真实目标 `MH_OBJECT` 通过（所有实际原始C源，无mock、无SDK substitutions），全部31对象和六组archive逐字节相同：

| 组件 | C++以外实际C源数 | 归档 bytes | 原上游相同C源数 |
|---|---:|---:|---:|
| 共通只读 FatVolume/QcomMdt | 2 | 8,144 | 2 |
| Audio GPR/AudioReach/Sequence | 3 | 56,952 | 1 |
| Power protocol/GLINK/RPMh 等 | 9 | 37,792 | 7 |
| Sensors/Rotate pipeline | 15 | 144,528 | 10 |
| USB固件格式解析（代码，不含固件） | 1 | 5,168 | 0 |
| WiFi QRTR | 1 | 6,688 | 1 |

共259,272 B。原31源 SPDX BSD-2-Clause-Patent及来源保持，10个FC差异源码未盲替换。实际全部对象、逐源SHA、每个archive SHA、工具chain、本地固定源码/板表头摘要、未链接符号与双次结果证明见 `coverage/peripheral-target-objects.json`。独立使用 `--peripheral-objects-out`，不和9个GPU叶归档假装合成整核，SDK依赖的kernel glue/固件读取、Apple目标Metal、动态目标与真实硬件均待独立验证。

## FC 相机与 USB 运行时实际源优化

* `--camera-out NEW` 编译执行完整原 FC camera、camera-extension-isp（138.171s/1.071s，exit0，ASan/UBSan0）。在真实 `CameraStream::streamLive`，只有原路径已经对当前 CPU-owned RAW whole payload invalidate、且 liveFrame 仅以 const RAW 复制而未重新arm，AE才复用此前同步；原检查另一个 DMA target、guard 扫描、未交付帧的 selective rows/tail 不变。前、后模拟各14次全帧同步且3次AE采样，重复行同步0；AE-only保留256行同步。rear AE cap 与原sensor偶数曝光约束一致；不替换 FC CCI、标定、AF 或 ISP板表。真实相机和目标 kext 未验。
* `--usb-out NEW` 将正式1.0 reader长gap处理接入原 FC `Sm8750Dwc3` 现有 cursor+bounded ring size 调用，保留三参 sleep policy、双端口所有权和原授权。2s reader gap之后允许真实forward cursor；只有 full ring + 尚未观察满环才确认至少一圈，不伪造其它不可辨识圈数；时间倒退重新 settle，不提前读。原 writer乱序、settle/overrun、resume、session 测试与新增gap/同index歧义/clock retreat，以及真实pending-off方法全部通过。未读取实体设备或实际console日志，目标USB/休眠仍待验。

逐组真实日志 SHA256 及实际候选源摘要见 [coverage/results.json](coverage/results.json)。本轮不重复计算旧参考计数。

## FC 触控笔与笔充电原板 runtime

正式上游 `PenFrame.h` 100ms missing-release参考策略有实际 FC 等价入口：本地 `FcPenRange.h` 只在checksum通过且真实codec解得Sample时续约，原明确lift、scan变更、FW恢复、sleep、stop调用统一FC release；在真实 `serviceStep` 缩短空闲最长60s的deadline，不在pen active时使用timer leeway，时钟倒退重新计时不产生假丢帧。保留实际 FC `StylusHid`、native8槽、1904×3040、现有rotation和扫描命令，不直接复制OnePlus笔类型和压力/倾角声明。真实成员函数从实际候选提取，fixture只替代HID传输；816组 angle×hover×deadline，附加ID/坏包/续约/显式lift/sleep/clock rollback，原touch-stylus/native/irq/wake/spi-timing五suite全部退出0，ASan/UBSan0。初次新fixture缺少 initializer_list 编译错误已留证；修正确实缺头后全新output通过。

同样的源码检查发现FC现有 CPS8601 `PenChargerSession::beginSuspend` 在首个非零boost仍在途、hboostActive尚false时可能不排入release；采用正式1.0的pendingNonZero条件但仅承认仍是同一有效charger PD，保留原实际串行 `PenHboostBridge`、两阶段回执及超时；FC原先高off_state至Running且arm IRQ后释放的启动顺序绝不替换。原14个完整测试＋上游在途init→零回复回归＋本地changed-PD拒绝，共16个函数全部通过。首次本地新assert把现有stock powerOff的offState错误期待为高，源码明确4路低，修正fixture并保留失败收据。两项均不改板电压、校准、物理协议，不声称真机或目标驱动已运行。

## FC 传感器条件订阅：只移植已具备实际本板数据的部分

正式1.0 `SensorsWatch.h` 服务发布通知的做法可以利用现有FC display和keyboard事件，但不能整体照搬：FC `SensorsGuard.c` 的SG_OFF、实际器件标量lux与独立pack加载不应删除。实际新 `Sm8750Sensors.cpp` 的 `Watched` 仍只由原worker采用真实服务，临时匹配通知只设置atomic publication bit并唤醒，下次立即做原actual class/provider lookup，采用服务后注销临时notifier。注册失败、未发布服务与原周期fallback保留（59次2s后30s），worker250/1000ms guard轮询不改；时钟回退、上限饱和及多次发布合并明确。键盘实际发送`erhai-keyboard-attached`并写CoverConnected；不消费的hall事件过滤，generic/attached保留；display旧消息均接收。此变更不增加任何传感器权限、DSP请求或校准。

`--sensor-out NEW` 在候选全源独立执行原4个实际C suite和真实通知回调/发现fixture，5/5 ASan/UBSan0。实际原rotate4917、wire240009、fixed1205161、orientation7591检查通过；通知发现61个退路deadline、延迟/重复发布、reg失败、解绑、时钟回退及精确消息选择通过，真实候选函数hash和正式上游BSD fixture hash见JSON。未把IOKit fixture当目标SDK；RGB CCT/True Tone或FC真实传感器标定仍设备/合法板数据待验。

## 独立审查补齐 USB 未满日志环的实质竞态

此前范围有限的长gap源测试PASS，但第二位独立源码审查明确指出：pstore writer迟到发布旧的未满header时，大gap的modulo ahead可能将未满环错判一圈；这可使reader错误读取未写入区域。以旧生成FC LogCursor和新合成ring回归真实编译测试，**6个断言FAIL / exit1**，未取得或发送任何真实console数据。实际修正优先认可未满size的绝对界限：仅 `written < cap && size >= written && index(size) == start` 才前进；size/start分读不相符与满环后陈旧partial拒绝。真实partial 2000→54000原回归仍过，长期停顿的full modulo因saturated size本质无法辨识晚写与真实换圈，旧圈数恢复仅估计，不证明准确lost-byte计数。新增逆向/撕裂/陈旧partial在新目录实际完整USB两套PASS，ASan/UBSan0；旧失败保留，详见 [USB独立审查收据](coverage/usb-review.json)。原授权边界、Dwc3 sleep/双port完全不变。

同一第二位源码审查还核对相机真实完成/other-target arm及const RAW复制之全帧同步、pen真实range/显式lift/recovery、pen rail pending PD和GPIO、FC sensor两类实际属性通知与guard；没有发现其他确定的阻塞缺陷，目标 IOKit/真实DMA/物理设备仍待独立认证。
