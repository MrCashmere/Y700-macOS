<!-- SPDX-License-Identifier: LicenseRef-MITNC-1.0 -->
# Y700 / TurnipMetal 1.1.0：固定区间的源代码评估

**结论：适合在独立分支按行为合入，不适合一次性替换 OnePlus 的整树。** 最优先是能在 FC 实际生成源码上证伪的两个显示错误；其次是可独立验证输出的编译器修正。10 位合成不是单行格式变更，呈现回调也不等于换一个线程。这两条都必须核对生产者、消费者和生命周期。六种配置均无本次实机结论。本文是**相对于起点**的功能处置与测试标准；分支后来实际移植了几项，以分支对应提交的源码和本轮测试回执为准，而非这份建议表。

## 1. 算对更新范围，再判断能否复用

| 对象 | 旧端点 → 新端点 | 固定资料 |
|---|---|---|
| 我方 FC | 基准 [906b98e](https://github.com/MrCashmere/Y700-macOS/tree/906b98e8ef53942a0c8327462468a59d0e1dc6d0)，实验源码 1.0.1 | [已做过的 1.0.1 适配](../v100/INTEGRATION_101.md)、[版本化输入](../v100/inputs.toml) |
| OnePlus 系统 | [c19de4b → 7e6ee04](https://github.com/yzddmr6/onepluspad-2pro-macos/compare/c19de4b5e850b762a1ce3d471b4d2b8133ddfad8...7e6ee045c7da64aacc8f24fb7ec8e6a7ea2e34e0) | 104 个提交、275 个端点变化路径；[tag 的图形锁](https://github.com/yzddmr6/onepluspad-2pro-macos/blob/7e6ee045c7da64aacc8f24fb7ec8e6a7ea2e34e0/pins/turnipmetal.lock.toml)明确指向下行 |
| TurnipMetal | [20f5184 → 39d81f4](https://github.com/yzddmr6/TurnipMetal/compare/20f51840c8c2849e208c6e60def9065c5ec51d14...39d81f482b9b9487c342f113470ca6cd59a47a90) | 32 个提交、100 个端点变化路径；[Mesa 锁](https://github.com/yzddmr6/TurnipMetal/blob/39d81f482b9b9487c342f113470ca6cd59a47a90/pins/mesa.lock.toml)仍是 `410402205e4a54f6b596f30afbfa48903b2a574b`，**补丁集**不同 |
| 同板第三方 | 不是以上两段之一，不参与计数 | 来自别的面板、根系统或多系统实验的报告，不是本分支回归；不导入其镜像、板级个体参数或未合并 PR 作为证据 |

[完整机器清单](delta_inventory.json)包含两条线的 **136 个完整提交号及主题**、逐提交涉及的类别计数、**375 个端点路径**的增删改状态及分类。两个仓库分开算，一个主题不等于一个独立特性，提交内改动的路径数亦不能直接相加当作净变化。清单是 Git 元数据，不是 375 个迁移通过的文件。复核器只遍历固定本地提交及树，禁止 Git 取网补对象，缺源就失败：

```sh
python3 -B y700_turnipmetal/v110/delta_inventory.py \
  --system /path/to/oneplus --turnipmetal /path/to/TurnipMetal \
  --check y700_turnipmetal/v110/delta_inventory.json
```

系统端点按用途：显示合成 31、DP 14、GPU SoC 20、输入/传感器 32、USB 16、电源/Type-C 18、蓝牙 8、Wi-Fi 12、UFS 6、音频 13、板表/锁 2、参考工具 17、文档/来源 22、排除范围的元数据 64。图形端点：AIR 编译器 13、Mesa 系列及许可证 17、运行时/像素契约 15、参考测试/工具 30、文档/来源 25。对安全、引导、安装及系统镜像路径只做文件名或提交元数据计数，不解析实现、不迁移、不运行。

## 2. 优先交付：两种“卡画面”不能混为一谈

| 上游改动 | 旧 FC 为什么有风险 | 迁移约束 / 必需反例 |
|---|---|---|
| [3d34a5d](https://github.com/yzddmr6/onepluspad-2pro-macos/commit/3d34a5daf55665987df024d56c9536fe59052219) — 帧显示时间 | `notify_swap_done_gated` 消费家族时间字段，但 FC 自行派发 VBL；没有订阅者不等于没有显示边沿。ABI2 的 FrameInfo 可能得到 0，无法仅凭成功完成 swap 证明时间正确 | 真实 IRQ 和硬件不可用时的软件 VBL 都取**连续时钟**，发布时读取；无订阅仍更新。电源切换和外屏重新接入不继承旧显示时间。ABI1 不改；release fence、等待者和“现在时刻”不是呈现时刻 |
| [b8dd03f](https://github.com/yzddmr6/onepluspad-2pro-macos/commit/b8dd03fd08424f04adb6c3b3fbf2d4f79dea6cef) — 家族队列只清 abort | `clean_queue_gated` 用最近已完成状态判断 no-op，但前面可有尚未完成的显示变化。“隐→显→隐”中最后一次隐不等于重复；预扫 ID 再手动 finish 会混淆完成所有权 | 未中止的请求保序进提交槽，abort 只由原通道回收。保留 FC 自有 `cursor_queue.stage` 针对**已出家族队列、未取走、无映射**光标交换的精确合并；这是不同阶段，不能把它删作“去重” |

检查**最终生成的两份翻译单元**：内屏 `Internal.cpp` 还经过 TM03 的 cursor/shot、TM100 的 blank/wake；外屏是独立 GOP，经 DP 生成与 drain/确认流程。只改 [FC 原始 GOP](../../y700-macos/drivers/soc/display/NativeGopDisplay/NativeGopDisplay.cpp) 或看到源里有函数名，都不算双路通过。布局还受 [display.py](../display.py) 的已有静态偏移校验约束；新字段不可随便插在已固定的成员前面。这里的结论未涉及触摸、灰色登录屏或 Android 返回故障的根因。

## 3. 图形栈：按跨组件的契约迁移

| 特性 / 源码坐标 | 已有的是什么 | 哪一层可合、哪一层仍缺证据 |
|---|---|---|
| 动态长度 memory fill、LLVM 原子 (`e492e03,8f98dd9`)；`compiler/{memory,translator}.cpp` 的 `Translator::change`、`AtomicRMW`、`AtomicCmpXchg` | 既有 AIR→NIR、Metal 内建原子和软件回放；不是新 LLVM 入口均已覆盖 | **可独立引入。** 同一输入对旧/新构建运行，核对非零/零长度、越界哨兵；区分 old value、exchange 成败、共享/设备空间及支持宽度。主机数值模型不等价于在真 GPU 上证明内存顺序 |
| bfloat / half / 带符号零 (`6f804ad,f3900ef,4c5b0aa,54e1b30,8cf834d`)；`precise.cpp::{halfRemainder,bfloatRemainder}`、`translator.cpp` | 旧 half 测试和 BF16 API 枚举不证明 bfloat 中间舍入 | **可引入。** 用结果的位表示对比（尤其 ±0、次正规、舍入中点），不能仅以浮点相等断言；half frem 避免半精度乘积二次舍入，bfloat multiply-add 按自身精度取舍。NaN 类别/载荷应分开比较 |
| texture 尾部可选参数 (`e90ed47`)；`compiler/texture.cpp` 的 LOD / bias / optional offset | 旧采样可处理更长的参数形态；已有顶点属性大偏移是**不同路径** | **可引入。** 只给 LOD、只给 bias、带/不带 offset 及未支持形态分别检查；不要靠统一填零吞掉一个真实操作数 |
| [Mesa series](https://github.com/yzddmr6/TurnipMetal/blob/39d81f482b9b9487c342f113470ca6cd59a47a90/mesa/series) 0060–0067 | 1.0.1 已有 NIR 编译内存回放及此前的补丁。基础 Mesa 没换，不代表编译行为没变 | **成套迁，分组验。** 0060/61 为 NIR search/循环 phi 范围；0062/63 为 ir3 spill 的 live-in 标志和记录释放；0064/65 为 ir3 legalize/调度状态生命周期；0066 为删块后的继续路径；0067 为 barrier 上不相干私有数组复制传播。前后使用一致工具链和同一批 shader，核对实际编译产物或可解释的中间表示、峰值内存、卡死超时；不把补丁应用成功或上游单个大样本当普遍加速 |
| [ade33df](https://github.com/yzddmr6/TurnipMetal/commit/ade33df) 队列呈现；`driver/{CommandBuffer,Queue}.mm`；`tellScheduled:since:error:` | 旧 FC 有 swap 及 fence、DP 拔线后的 drain；这不是 ObjC 端 scheduled 回调协议 | **有依赖。** 没有 handler 保留快路；有 handler 从串行队列送达，commit 后仍可请求呈现通知。测持锁 commit、乱序提交、失败与销毁、回调注册顺序、显示侧迟到通知及不得重复释放。Linux CPU 模型可复核顺序，不可证 Apple runtime 的对象生命周期 |
| `c4e3848` hazard 查找减少临时 retain；`driver/Hazards.h,Draws.mm` | 已有资源 hazard / retirement / heap | **可单列**测试 cache hit/miss 和资源释放的持有者；勿把“少 retain”表述为 FC 帧率变高 |
| [5a74bac](https://github.com/yzddmr6/TurnipMetal/commit/5a74bac) + [b371cdd](https://github.com/yzddmr6/onepluspad-2pro-macos/commit/b371cdd) + `7d9bf09`；`Texture.mm::tenBitFormat`、`DpuUbwc.h::kFormatTenBit`、`userland/gop-shot/Decompress.m` | 已有 FC 两 VIG、每半屏 952 列、独立 DP 压缩/回退和截图；UBWC 表示布局，不等于像素通道深度 | **不能只合生产端。** 压缩 compositor 帧以 `VK_FORMAT_A2B10G10R10_UNORM_PACK32` 写、DPU 在 UBWC 上置十位标志，恢复线性显示时清除。即使两版本 `surfacePixels()` 布局计算相同（头文件差异只在注释），原字节中的颜色解释已变。内屏两半、外屏单/双管、线性与压缩切换、主色通道、alpha、截图同步测试；上游 dither 输出八位不等于 FC 面板物理十位或 HDR |
| 用户态 Metal4/设备 API | 两端之间 `driver/metal4/` 与 `kernel/` **无净源码路径改动**；旧 FC 自有 argument/descriptor/heap 行为回放仍要保留 | 新的公共编译器/纹理/队列会影响 Metal4 上层。不能据无直接差异重报“完整 Metal4”；CI、旧跑数和能力查询不能证明段错误修复后的真机应用正确 |

## 4. 板级、外设及不该直接合入的内容

| 模块 | 上游新增（提交 / 实际路径） | FC 既有能力与建议 |
|---|---|---|
| DP 与热插拔 | `71ff7eb` 分项 EDID；`da957ae` AUX 回答丢失降低当前速率再训练；`29240b1,afffc36,b29c776` 停扫与热插拔/模式完成。见 `drivers/soc/dp/{DpEdid,DpHotplug,DpLinkTrain,DpTestSink}.h` | [已做](../v100/DP_MODE_RESTORE.md)相同外屏确认模式恢复与代次检查。可合 parser、速率降级和双模式宿主 sink；拆开验证短读、坏块、重插新代次、假成功。保留 FC 租用、停扫及 DMA 资源交还，不把虚拟 4K sink 说成外接 4K 实测 |
| 内屏刷新 / 颜色 | `365fcd7,fce57b5` 休眠时延后切换、被拒不留寄存器残态；`ab1b60a` 线性光颜色矩阵；`65ccd09` 输入结束静态 30 Hz | [已有](../v100/PANEL_COLOR.md)白点/夜览及两路同步、四档 60/90/120/165 Hz。旧编码域增益修正 ≠ `DpuUcsc.h` 全矩阵；OnePlus UCSC 块列表不可移植到 FC 原表。建议用状态机迁移延迟/回滚，保持 FC 时序；**不据此增设 30 Hz/144 Hz 默认档** |
| GPU SoC / 电源 | `c457af4,3b47a26,67ddc54` 的 `A830Governor.h` 工作/视频/动画时窗及低电量策略；`8133066,ff75edc,772fede,97f4c92` 的寄存器访问/诊断 | 主机可转同一工作负载序列核对决策和空闲恢复；保留本板频率、带宽和 **1536 MiB WindowServer 预留**。不复制 OnePlus 的 607 MHz 档、未经确认的电压/时钟表和功耗数字 |
| USB 与供电 | `239f0fe,60bc27e,e152032` DWC3 角色、HID、限定 OnePlus Gen1；`a0013b3,806807b,34fcef1` UCSI 电流方向和会话关闭 | [FC USB](../v100/usb.py)与[电源](../v100/power_candidate.py)有独立双口/睡眠/弱供电模型。可吸收失效/重复/逆向事件测试；不照搬板级限速、泵控制或电流上限。协议通过不等于获得快充瓦数 |
| Wi-Fi / AirDrop | `6c62c82,d86c31c,7106938,d925428`：系统 AWDL 信道调度、关联中按需扫描、企业网关联状态与 64 位计数；`WifiAwdlBridge.h,WifiDp.h,Sm8750AirLinkState.h` | [已有](../v100/wifi_candidate.py)FC 分配池、AWDL 初始丢帧统计与板级白名单。可先迁计数跨 4 GiB、保持关联的调度状态机；需验证掉线/恢复时区分关联、IP 和可用服务。不能从关联状态推出企业网可用或 AirDrop 吞吐 |
| 蓝牙 | `c98454b,ce83601` 的等待/FIFO 与 `848ba02,e9aecf0,140c90e` 的扫描、命令完成、UART 进展；`ErhaiBtHciShim.h,BtBringup.h` | [已有](../v100/INTEGRATION_101.md)FC 已提交帧完整性、可睡等待和 FIFO 尾部处理。应逐行为对账而非按相同主题重复合入。两次 scan 状态、晚到 command complete、暂停/恢复次序须在生成的 FC worker 上验；参考 HCI 通过非 RF 验证 |
| UFS | `6d61acd` completion 线程，`11e111c` WriteBooster；`NativeUfs.cpp,UfsAsyncQueue.h` | [已有](../v100/storage.py)五槽带宽及 FC 等待/恢复。可重放 direct wait、并发消费与恢复交界，保留完成归属。WriteBooster 依赖具体 UFS 能力、电源和介质状态；**不得按 256/512/1TB 容量猜测启用**。不运行磁盘或设备写入测试 |
| 触摸、笔、旋转、键盘 | `eab7b85,99331e4,4768de0` 键位随实际显示方向锁存；`191108b,5d7229a,3aa7924,f562222` 笔/盖附着状态；`ca2a842,292fbec,99d2b9a` 软键盘/组合键 | 保留 FC [触摸](../v100/touch_candidate.py)、[笔](../v100/pen_charger_candidate.py)、[传感器](../v100/sensor_candidate.py)路径。可迁按住时旋转/丢失 release、修饰键双击等策略。盖/笔供电和硬件唤醒需 FC 配件身份；不能以他板触摸报告推导 FC 已能开屏或输入 PIN。不改系统登录/认证路径 |
| 音频 | `8a93513` ADC 数字增益，`313cbca,6ce731f` 只读输入 tap 与可选软件 AOP/HAL。见 `CapturePipeline.cpp,AudioInputTap.h` | [已有](../v100/audio_candidate.py)本板音频路由。增益先用静音、饱和、改变音量的 PCM 矢量验证；只读 tap 是独立范围，不默认采集、常驻唤醒或打开麦克风。上游模型不等于 FC 实录、功耗或 Siri 可用 |
| 相机、编码 | 两端 `drivers/soc/camera/`、`drivers/soc/video/` 无净路径变化 | 保留[前摄](../v100/camera_candidate.py)和[竖屏编码](../v100/PORTRAIT_ENCODING.md)。不得重新标记为 1.1 的新增；动态时钟改动可能带来回归，应复跑旧负载 |
| 其他 | 版本文档、翻译、测试清单/格式、bench 与来源补充；另有系统/发行专用路径 | 值得吸收测试选择、可复现基准及来源署名，不复制工作流权限、板级包、镜像或私有材料。保留原 SPDX/NOTICE，包括 AetherMetal / 其他贡献来源及 Mesa MIT 系列；“本板适配”不等于第三方代码变成我方原创 |

## 5. 本次真的执行了什么

1. 固定端点，逐提交、逐路径重新生成清单，再用 `--check` 比较全部字节。两个区间无 merge commit，逐提交的直接父对象含义明确。输出 SHA-256 为 `4faf32eae63c17f1771523af22111169addc202c005e36270ac64b5638133cc5`（84,987 字节）。
2. 在干净 OnePlus **7e6ee04** 的参考树，分别编译并运行 HCI shim、audio input tap、UCSI charge contract、UFS async queue，**4 个二进制退出码均为 0**。它们验证参考实现和夹具可运行；都不是 FC 生成驱动或真机测试，不加进本分支的功能通过数。使用 x86_64 Linux、G++ 14.2.0、ASan+UBSan；初次默认运行时 LeakSanitizer 因 ptrace 拒绝退出。重跑只关闭泄漏检测，因而**没有内存泄漏通过结论**。下方仅使用常规数据结构、主机假设备与临时输出：

```sh
# 在系统 7e6ee04 的源码目录；OUT 为专用临时目录
set -eu
OUT=$(mktemp -d)
export ASAN_OPTIONS=detect_leaks=0
run() {
  c++ -std=c++20 -O1 -Wall -Wextra -Werror -pthread \
    -fsanitize=address,undefined -fno-sanitize-recover=all -no-pie -fno-pie \
    -I"$2" "$2/$3" -o "$OUT/$1"
  "$OUT/$1"
}
run hci drivers/soc/bluetooth tests/hci_shim.cpp
run capture drivers/soc/audio tests/input_tap.cpp
run ucsi drivers/soc/power/Sm8750Power tests/contract_host.cpp
run ufs drivers/soc/ufs tests/async_queue.cpp
```

3. 本轮不能复用旧 SHA 的 161/161 作为新分支 CI；也不能把 360/362 等不同口径的上游图形案例、接口数量、OnePlus 功耗，或 donor 的个别用户记录作为本机结果。

## 6. 可交付层次与六个 SKU

| 主机配置 | 12+256 | 12+512 | 12+1TB | 16+256 | 16+512 | 16+1TB |
|---|---|---|---|---|---|---|
| FC 共用源级算法 | 可做 | 可做 | 可做 | 可做 | 可做，现有锁指向此配置 | 可做 |
| 该配置独立内存/容量与设备定向验收 | 未验 | 未验 | 未验 | 未验 | 本轮未验 | 未验 |
| FU 或其他板版等价性 | 未建立 | 未建立 | 未建立 | 未建立 | 未建立 | 未建立 |

上表“可做”不是六台通过；它只说明用户态算法和主机模拟不依赖该容量，没有覆盖设备识别、内存压力、实际扫描、电源或存储。目标系统配套依赖、硬件和可恢复性条件没有在此验证。**分支可交付的是可复核的源码/测试，而不是安装承诺。** 不发布 Release，不产生或上传包，不把源码版本与历史包版本绑定。PR 评审应分别勾选：实际产物进入 FC 路由、旧反例确实失败、新反例和正常路径通过、旧包/源码入口未被改变；运行时或硬件的证据单列，未知保持未知。


### 第三阶段相对于本基准的进一步处置

本章前面的建议表仍是固定上游区间的初始对照，真正执行进度以 [第三阶段明细](README.md#第三阶段可复验的新增实验不提升默认能力) 和对应收据为准。独立实现 connected-scan 普通生命周期和刷新拒绝事务回退；验证已随 FC8 纳入的 hazard 查找；10-bit 和 async 各有实际生成的条件源码实验/回放，不将它们置为默认。新 producer 的真实 per-content encoding 证明、Apple 回调早执行/等待重入及框架契约依旧阻塞。原 FC8 采样、已知四档模式、1536MiB 预留，以及 VERSION/历史包/UniToolKit 的版本语义不变。任何本轮宿主结果不改上表六 SKU 的硬件未验状态。
