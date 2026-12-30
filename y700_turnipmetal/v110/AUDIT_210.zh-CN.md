# TurnipMetal 1.1.0：R111–R210 离线源码核验

**最值得合入的不是计数，而是一个真实的缓存修复：**合法 sampler 描述中的 `+0.0` 与 `-0.0` 相等，旧 FC8 却可能分配到不同的缓存键。现在它们能复用同一项。下面的 100 轮经独立分支远端的干净检出重跑；此前 R1–110 不计入新增轮数。

**结果：新增 100/100 PASS，14,038,120 项异构断言、样本或字节比较，0 失配。** 不要把字节数当作性能、硬件功能数或整机通过率。重建的原 24 项可执行门为 21 项正常通过、3 项按设计拒绝。另有 1 项 Apple CF/IOKit 在 Linux 未运行，仍是 BLOCKED。历史 R1–10、R11–110 和 UniToolKit 6 项均重新运行，不将读取旧日志当作一次新实验。

| 身份 | 值 |
|---|---|
| 基线 | [5d015be](https://github.com/MrCashmere/Y700-macOS/commit/5d015be2c6bcbdfe6b213845c3de729773d7c4ee)（前次封存提交） |
| 受测功能提交 | [afce428a9468a7487627c4362ef1188c81d75af6](https://github.com/MrCashmere/Y700-macOS/commit/afce428a9468a7487627c4362ef1188c81d75af6)，tree `02109e662d7d47816c07d20f05d05228b6488ba7` |
| 受测范围 | TB322FC 普通生产源码、生成物、保留的相机/视频 stage、宿主 C++/C 模型；非 TB322FU 验证 |
| 环境 | Linux x86_64；g++ (Debian 14.2.0-19) 14.2.0；Python 3.12.16；C/C++ 探针 ASan+UBSan，未启用 LeakSanitizer |
| 未做 | 不访问设备，不生成/写入固件，不链接 Apple 目标，无启动、BL、双系统、真实 GPU/显示/无线/编解码、性能或整机 1.1.0 完成的结论。无 CI、Release/tag 或 main 更改。 |
| 证据 | [机器摘要](evidence/audit210/final/sealed-summary.json) · [R111–210 完整收据](evidence/audit210/final/new100/verification.json) · [原24项收据](evidence/audit210/final/full/verification.json) · [原十轮](evidence/audit210/final/ten/verification.json) · [前100轮](evidence/audit210/final/prev100/verification.json) · [六项工具回归](evidence/audit210/final/unitoolkit.log) |

## R150：为什么相等的采样器会查不到

生产路径是 `driver/States.mm` 将 LOD 数值传入 `SamplerState`，`reserveSampler` 用它查询 `unordered_map<SamplerState, Sampler, SamplerHash>`。默认相等比较把正、负零视为相等；旧哈希却读取全部 24 字节，保留了这三个浮点字段中零的符号位。对一个哈希表来说，**相等的键必须有相同的哈希**。不需要实机就能证实这项合约被违反。

固定 Mesa 的非加密哈希实现、真实旧/新 FC8 函数及相等比较，同一组 64 种合法 sampler × 3 个字段，排除 NaN。旧码 832 项检查中 **384 项失配**：192 次哈希不相等，192 次等价查找失败；新码 832 项全部通过。修复只规范化用于计算哈希的副本，不改 sampler 的真实 LOD，不改非零值、硬件或上游输入。旧/新 `backend/heap.cc` 的 SHA-256：`95b63ed6981dce00f4df8675dd629fa97128cd5d5fdc4c3da5f1386224a0308c` → `4639ee6cc096212696bdd4e3fa2b13cc3dd0b6fff41e4dfd1395e2134aa0346d`。[修复补丁](audit210/gpu/sampler-zero.patch) · [生成入口](formats/materialize.py) · [同组对照](evidence/audit210/final/new100/gpu/result.json)。这不是对实际 GPU 内存、帧率或耗电改善的测量。

**排除一个误报：**USB 描述符辅助函数若单独只给 3 字节，无法回填完整的 16 位总长。生产路径先用 4096 字节暂存构造描述符，再按请求长度截取。不能把辅助函数的非生产调用报告为短请求设备故障，因此没有为其修改 USB 代码。

## 分组与独立阶段提交

|新增轮号|领域|本次干净回放检查数|来源与边界|阶段提交|
|---|---|---:|---|---|
|R111–130|FC 显示：像素、脏区、工作队列|3,628,702|直接编译由完整入口生成的 FC 外屏显示头；无实际帧输出。|[b1e5f394](https://github.com/MrCashmere/Y700-macOS/commit/b1e5f3945e122d4bcfa698afa434c8b200682336)|
|R131–150|FC8 图形资源：通知、回收、普通 descriptor|8,425|FC8 实际导出；Mesa 固定提交。通知器使用 CPU 模拟 kernel；未运行 GPU、真实 Metal 或 XNU。|[dd3f40a9](https://github.com/MrCashmere/Y700-macOS/commit/dd3f40a9f608e3c1b4f346e9a17d9134b6d1c1cf)|
|R151–170|相机与视频：沿用的 FC 生产 stage|10,050,480|使用留在当前源码树内的 FC v100 校准相机/视频生成入口，不将其列为新完成的 1.1 目标接线。主要数量是像素/缓冲区字节。|[840d9c91](https://github.com/MrCashmere/Y700-macOS/commit/840d9c9186a1d60757ed4a863e1b1f2fa9b3b8f9)|
|R171–190|键盘、触控、传感器、电池只读遥测|156,861|下游生产源码、生成的板参数与 FC 电源候选；不读取真实触摸或电池。|[05088c33](https://github.com/MrCashmere/Y700-macOS/commit/05088c332ab4fc4e21f2821c95c9a5ae25d8a30a)|
|R191–210|FC Wi-Fi 队列与下游 USB NCM|193,652|前十轮来自实际 FC Wi-Fi stage，后十轮为仓库下游 USB NCM 普通源码。不声称这证明 1.1 目标 USB 链接、射频或吞吐。|[29d3e667](https://github.com/MrCashmere/Y700-macOS/commit/29d3e667ec378a763ef11697d82d28427324ea46)|

## 逐轮输入、独立判据与结果

### FC 显示：像素、脏区、工作队列

|轮|实际源码／风险|输入与边界|独立判据|结果（检查 / 失配）|
|---|---|---|---|---:|
|R111|255 分母的全域整数最近舍入<br>`display/dp/drivers/soc/display/NativeGopDisplay/GopCompose.h::mul255`|0..255 的全部因子对|独立整数除法 (a*b+127)/255|65,536 / 0|
|R112|透明层在不透明像素上的颜色通道舍入<br>`display/dp/drivers/soc/display/NativeGopDisplay/GopCompose.h::blendOver`|全256个alpha值，每值128组独立确定性RGB；含透明和全不透明端点|逐通道有理数混合、最近整数；不测试硬件光标|32,768 / 0|
|R113|IEEE binary16 输入到8bit亮度<br>`display/dp/drivers/soc/display/NativeGopDisplay/GopCompose.h::halfToByte`|全部65536种位模式，含次正规、无穷、NaN、负零|独立 long double ldexp 解指数和四舍五入，负数/NaN钳制为0|65,536 / 0|
|R114|扩展范围 b3a8 的三颜色通道次序及原地转换<br>`display/dp/drivers/soc/display/NativeGopDisplay/GopCompose.h::convertSpan`|1024个代码，三通道互异排列并比较独立输出/原地输出|384..894线性映射及独立位字段解码|2,048 / 0|
|R115|末行实际字节范围及无符号溢出边界<br>`display/dp/drivers/soc/display/NativeGopDisplay/GopCompose.h::surfaceRowsFit`|长度、偏移、步幅、行大小及高度的9^5组，包括UINT64_MAX与空高|128位乘法和分步加法覆盖最末实际可见字节；不分配任何超大缓冲区|59,049 / 0|
|R116|相交矩形按像素定义的裁剪<br>`display/dp/drivers/soc/display/NativeGopDisplay/GopCompose.h::intersect`|正负坐标、空矩形及不同边长度与固定区域相交|独立整数像素成员关系，两区域同时包含时才出现|176,400 / 0|
|R117|光标glyph无效范围必须回退<br>`display/dp/drivers/soc/display/NativeGopDisplay/GopCompose.h::glyphRect`|越界起点、零面积、超过表面尺寸、错误hotspot及可裁剪尺寸|按可见范围验证hotspot，合法为裁剪glyph，否则整个surface|11,520 / 0|
|R118|旧/新光标损伤覆盖与分离区域<br>`display/dp/drivers/soc/display/NativeGopDisplay/GopCompose.h::cursorDamage`|屏内移动、多种面积及空光标；枚举像素|所有旧与新区域必须被覆盖；拆分成两个区域时不得多写像素|1,730,912 / 0|
|R119|脏区域报告的已知性与面板交界<br>`display/dp/drivers/soc/display/NativeGopDisplay/GopCompose.h::dirtyRegion`|原生1904×3040、坐标/长度边界65535/65536/65537，报告位开关|独立有效范围、交界面积和坐标|1,494 / 0|
|R120|实际三段逐行合成：基面缩小、光标离屏及混合<br>`display/dp/drivers/soc/display/NativeGopDisplay/GopCompose.h::composeRow`|带行填充的13×7基面、5×4光标、15×10面板；多位置与子行，哨兵|逐像素独立选择底层或黑色，再按透明度混合；未写区不变|52,500 / 0|
|R121|四层提交对surface引用增退账本<br>`display/dp/drivers/soc/display/NativeGopDisplay/GopCompose.h::applySwap`|全部16种mask，每层旧/新指针各三个选择（含空）|独立按层计算最终引用、是否新增或退回引用；同引用不重复计数|1,259,712 / 0|
|R122|损伤序号间断一次性消费及32bit回绕<br>`display/dp/drivers/soc/display/NativeGopDisplay/GopCompose.h::SwapSequence`|三种起点，全部256种八次连续/跳序|独立前序+1判断，gap首次置位，take后必须被清除|12,288 / 0|
|R123|损伤审计随机点的排除区域与配额<br>`display/dp/drivers/soc/display/NativeGopDisplay/GopCompose.h::auditPoints`|包含1×1、1904×3040，多种配额与覆盖区域，确定种子|边界及排除集合逐点判断；无排除区必须达到配额|6,276 / 0|
|R124|刷新不得抢占尚未绘制的普通交换工作<br>`display/dp/drivers/soc/display/NativeGopDisplay/GopCompose.h::offer`|1024种十次普通/刷新顺序|独立状态：首次接纳、刷新遇普通丢弃、其他合并；被替换serial精确回报|20,480 / 0|
|R125|合并等待工作仍覆盖双方未绘制损伤<br>`display/dp/drivers/soc/display/NativeGopDisplay/GopCompose.h::mergeJobs`|三种kind全组合，全部frameAll与overlayChanged组合|独立较大kind、最新serial以及每像素损伤覆盖|5,544 / 0|
|R126|延迟提交与被读引用的回收时序<br>`display/dp/drivers/soc/display/NativeGopDisplay/GopCompose.h::admitSwap`|三种defer，是否读、是否刷新、是否有工作、是否释放读者引用|独立按完成规则算等待serial、停止刷新及槽占用；不模拟线程调度|96 / 0|
|R127|延迟完成队列绕环后仍按序返回并保存元数据<br>`display/dp/drivers/soc/display/NativeGopDisplay/GopCompose.h::InFlight`|5槽队列在32组1000次确定事件中反复装入/退回并跨索引边界|独立std::deque记录和完成serial门槛；校验ID、起始时间、容量和空状态|106,647 / 0|
|R128|层0关停后再出现必须进行完整合成<br>`display/dp/drivers/soc/display/NativeGopDisplay/GopCompose.h::Pipeline::swapJob`|512条8步序列，普通显隐、脏区域允许开关|独立记录是否曾关闭、刷新倒计时、工作content/serial计数|14,080 / 0|
|R129|拒绝非法行写入后不得修改目标缓冲区<br>`display/dp/drivers/soc/display/NativeGopDisplay/DisplayCopy.h::writeRow`|合法640×480、非法矩形边界及行坐标；仅执行被拒绝组|独立矩形与目标边界，拒绝后完整缓冲区字节不变|568 / 0|
|R130|RGB565快速存储路径的非对齐与尾像素<br>`display/dp/drivers/soc/display/NativeGopDisplay/DisplayCopy.h::store565`|16种目标偏移、8种源偏移、长度0..40|独立逐通道量化、LE字节写入及前后哨兵；不调用硬件|5,248 / 0|

### FC8 图形资源：通知、回收、普通 descriptor

|轮|实际源码／风险|输入与边界|独立判据|结果（检查 / 失配）|
|---|---|---|---|---:|
|R131|共享事件已经达到的回调必须同步调用<br>`driver/Notifications.h::add`|5组已达事件值（零、32位边界、64位上限）与所有不高于其的阈值|调用者线程身份、回调已执行、无线程生成|30 / 0|
|R132|共享事件分配 alarm 失败不得保留请求<br>`driver/Notifications.h::add/placeFor`|连续1–12次 alarm 分配失败后一次成功|失败回调未执行、无工作线程；后续确切成功一次|126 / 0|
|R133|同值通知各自执行并保持注册顺序<br>`driver/Notifications.h::run`|同一阈值的2、9、64、257个监听者|等值 multimap 插入顺序；阈值前无回调，阈值后各一次|672 / 0|
|R134|同一事件多生产者同时注册<br>`driver/Notifications.h::add/run`|2/4/8个主机线程同时为相同事件注册64个逐级阈值；逐级推进|集合账本每级恰为应到达的各生产者 ID，无重复|387 / 0|
|R135|通知回调可再注册未来通知<br>`driver/Notifications.h::run/add`|2、4、16步回调内部向同事件注册下一值|独立整数次序与注册成功账本；回调没有锁死|66 / 0|
|R136|刚进入 kernel wait 前已达事件不会丢失<br>`driver/Notifications.h::run`|24次确定暂停在 fake kernel wait 入口；此时完成事件再释放|暂停时无回调，解除后只回调原 ID 一次|120 / 0|
|R137|通知持有对象仅在回调之后释放<br>`driver/Notifications.h::run`|16个 weak_ptr 探针，注册后释放调用方自己的引用|通知前对象存活，回调读到 ID，回调后引用释放|64 / 0|
|R138|不同 sleeper 的回调不彼此阻塞<br>`driver/Notifications.h::placeFor/run`|12次一号 sleeper 第一回调受控阻塞；3个不同事件超过 fake kernel 两点容量|第二 sleeper 仍先完成独立事件；释放后第一组其余回调可达|108 / 0|
|R139|追加更晚监听不必再次唤醒 kernel<br>`driver/Notifications.h::add`|睡眠明确开始后追加2/9/64组逐增阈值|alarm ring 计数不增长；目标达到后逐值有序交付|159 / 0|
|R140|事件失去外部引用后仍保持通知所有权<br>`driver/Notifications.h::run/add`|12例注册事件后释放调用方引用，临时恢复引用推进后再释放|待处理期间强引用存在，回调后 weak_ptr 失效，ID 未丢|48 / 0|
|R141|最前部零值命令无需等未来完成<br>`driver/Retirement.h::push/finishDone`|1/2/4/8/16/32/64个未提交命令先于一个值1的工作|值0时仅清理前序未提交项，值1后最后项才完成|141 / 0|
|R142|已完成时间线必须等发布工作<br>`driver/Retirement.h::wait`|工作1/3/16之前时间线已经完成；等待线程先进入，迟后发布|未发布时等待不能返回，发布完成后等待及对应回调完成|9 / 0|
|R143|时间线提前全部完成时 wait 只清理调用者所需前缀<br>`driver/Retirement.h::push/wait`|128种7命令提交/拒绝组合，分3批发布，时间线事先升到终值，再逐值等待|独立自增有效序号账本：即使后来工作已完成，较早值的 wait 也只清理到自己的值；覆盖旧R80未测 wait 上界|576 / 0|
|R144|并发清理线程不可重复调用已完成命令<br>`driver/Retirement.h::finishDone`|2/8/64个已完成命令，8个线程 barrier 并发清理|完整每个ID恰一次、按提交顺序|77 / 0|
|R145|完成回调内部可发布下一批工作<br>`driver/Retirement.h::finishDone/push`|2/8/64步回调链，时间线预先达到终值|回调嵌套发布与外部清理不死锁，严格顺序|77 / 0|
|R146|后续完成回调阻塞不妨碍更早等待者<br>`driver/Retirement.h::wait`|2/7/16个工作，最后一回调握有 finishing 锁；每个更早值独立线程等待|最后回调未释放之前全部更早调用者返回；最终工作各一次|9 / 0|
|R147|compute imageblock offset 与尺寸编码互不重叠<br>`shader_abi.h::imageblockPlace`|6组16对齐偏移至32752，7×7组合法宽高|按字段位置独立整数除余解码|294 / 0|
|R148|不同 shader stage 的 push constant 地址布局<br>`shader_abi.h::recordAddressOffset/bufferTableOffset/pushConstantBytes`|全部5种 Stage，直接与完整记录两种布局|固定独立布局表，64位地址、记录尾偏移边界|22 / 0|
|R149|8个颜色附件编码在24bit内彼此独立<br>`shader_abi.h::CompileKey::setColorCode/colorCode`|512组6种合法代码，每附件恰一次，顺序置换|独立三位字段算术及全部8项读回|4,608 / 0|
|R150|Sampler 相等的正负零必须具有相同哈希<br>`backend/heap.cc::SamplerHash / shader_abi.h::SamplerState::operator==`|64组正常 sampler 字段×3种 float LOD 位置，正负零；另核对其余有限非零输入及正零原hash；不包含 NaN|相等 key 必须 hash 一致且可按等价键在 unordered_map 找回槽；非负零原有 hash 必须不变|832 / 0|

### 相机与视频：沿用的 FC 生产 stage

|轮|实际源码／风险|输入与边界|独立判据|结果（检查 / 失配）|
|---|---|---|---|---:|
|R151|对焦控制器校准区间规范化<br>`Elden calibrated camera/ErhaiCameraAf.h::erhaiAfInit`|6种远点DAC×7种近点DAC，含倒置、窄区间、越界以及旧状态污染|1023界限、32最小跨度及默认120/760的独立整数区间模型|84 / 0|
|R152|手动对焦不受自动场景变化影响<br>`Elden calibrated camera/ErhaiCameraAf.h::erhaiAfSetManual,erhaiAfUpdate`|7个指令DAC，40个不同合成亮度和清晰度样本|明确1023饱和阈值与manual hold的稳定输出，每次保留输出哨兵|287 / 0|
|R153|机械稳定及流水线延迟期间不污染粗扫最大值<br>`Elden calibrated camera/ErhaiCameraAf.h::erhaiAfUpdate`|5种settle帧×3个合法扫描范围，稳定窗口注入大幅虚假峰值|独立步长计划与已确认粗扫最大值账本；不采纳settle帧|691 / 0|
|R154|锁定对焦重触发精确门槛及连续帧去抖<br>`Elden calibrated camera/ErhaiCameraAf.h::erhaiAfUpdate`|7级清晰度×7级亮度跨阈值×3个先前streak；先插入正常帧再连续5个输入|百分比界限75/145/22及五帧阈值，独立判定每次状态|1,911 / 0|
|R155|锁定冷却期不产生动作且参考值只增<br>`Elden calibrated camera/ErhaiCameraAf.h::erhaiAfUpdate`|3级初始清晰度×2级亮度，15帧非单调值|独立前缀最大值、首次亮度和剩余冷却期账本|180 / 0|
|R156|同Bayer相位梯度及噪声门限定量核验<br>`Elden calibrated camera/EldenSharpness.h::erhaiIspFocusScoreLinearScalar`|3宽×3高×3横斜率×3纵斜率×5噪声门槛的合成平面|线性函数的步长4差分闭式公式，以及实际中心样本算术平均|810 / 0|
|R157|锐度ROI越过画面边缘与空交集<br>`Elden calibrated camera/EldenSharpness.h::erhaiIspFocusScoreLinearScalar`|5种X×5种Y×4宽×4高；含最小ROI拒绝及完全出界|枚举每一个可合法取±2邻点的中心；独立累计能量与均值|400 / 0|
|R158|相机租约只获取最旧的Ready槽<br>`FC CameraLease.h::leaseOldest`|64种三槽状态组合×6种序号排列|独立时间序选择与槽状态账本，其他槽保持不动|1,536 / 0|
|R159|普通帧释放需要准确租约代次<br>`FC CameraLease.h::releaseLease`|4种当前状态×5槽×3版本×3序列；重复释放|明确Held、有效槽、ABI版本与准确序列四条件，重复释放无副作用|360 / 0|
|R160|ISP纵横比例中心裁剪与Bayer对齐<br>`FC calibrated ErhaiCameraIsp.h::erhaiIspCropRect`|5宽×4高×5目标宽×4目标高，包括实际FC后摄宽2104|枚举一边保持完整且另一边最大合法偶数长度，比较中心起点|800 / 0|
|R161|RAW10只解包请求行且保持旋转和padding<br>`FC calibrated ErhaiCameraIsp.h::erhaiIspUnpackRows`|4宽×2高×2行padding×2旋转×4黑位，只执行子条带|独立生成10位像素与四像素五字节MIPI布局；按坐标逆变换逐像素比较并验证未请求行及尾部|43,392 / 0|
|R162|降噪历史的几何生命周期及重复释放<br>`FC calibrated ErhaiCameraIsp.h::erhaiIspDenoiseEnsure,DenoiseReset,DenoiseFree`|3宽×3高；同几何、等大小转置、非法奇宽、清除及两次free|内存地址与容量账本、几何变化使历史无效、失败时保留原历史|54 / 0|
|R163|Tone LUT首次并发读一致性<br>`FC calibrated ErhaiCameraIsp.h::erhaiIspToneLut4096`|8个真实宿主线程barrier后首次读完整4096字节|独立双精度Hermite基函数+sRGB数学参照允许1LSB舍入差，线程之间严格逐字节相等|32,768 / 0|
|R164|视频平面末端几何整数边界<br>`FC vt/Sm8750VideoVTContract.h::extent`|4偏移×5stride×5行数×4行宽×3容量，包含零和64位上限|128位完整末端表达式独立比较|1,200 / 0|
|R165|线性NV12/P010表面合同的拒绝条件<br>`FC vt/Sm8750VideoVTContract.h::surface`|两位深×两宽×三padding×七场景；短容量、重叠、非线性、平面数/宽度或格式错误|独立最后活跃行计算，恰好足够成功，每个单独变更拒绝|84 / 0|
|R166|奇数tile尺寸保留色度半采样且坐标为偶数<br>`FC vt/Sm8750VideoVTContract.h::placement`|两位深×4X×4Y×5宽×5高；有效与边缘裁剪|独立偶数坐标和矩形包含关系；画布为严格420双平面|800 / 0|
|R167|完整及tile分段复制与发布前cache-clean<br>`FC vt/Sm8750VideoVTSurface.h::copyPlaced,copyAndPublishSegments,copyTileAndPublishSegments`|两位深×两模式×四片段跨度，合成源；奇数tile与有padding目标|逐行构造预期完整数组并比较，所有实际修改的样本落在记录的clean区间内，仅一次finish|1,382,924 / 0|
|R168|分段复制窗口失败不发布半成品<br>`FC vt/Sm8750VideoVTSurface.h::copyPlaced`|同几何，确定在首、中、末窗口回调拒绝，不向实际映射写入|失败停止、无finish，所有目标字节仅可保持哨兵或为对应的预期像素；无真实缓存/映射|8,580,144 / 0|
|R169|视频完成标志只保留异步及丢帧语义<br>`FC vt/Sm8750VideoVTContract.h::completionInfo`|256个普通flag组合×2图像状态×4返回码|独立位0传递及无图像/错误置位1|2,048 / 0|
|R170|公共复制入口预检不触发窗口或发布回调<br>`FC vt/Sm8750VideoVTSurface.h::copyAndPublishSegments`|有效原生layout后7种单项无效几何/表面条件|与R165单函数不同，检查真实复制入口的源/目标预检抑制所有副作用，目标逐字节不变|7 / 0|

### 键盘、触控、传感器、电池只读遥测

|轮|实际源码／风险|输入与边界|独立判据|结果（检查 / 失配）|
|---|---|---|---|---:|
|R171|BLE消费键优先序与填充位隔离<br>`BleReports.h::applyKeys`|全部512种9位集合×两种填充位；超过两键不挤进普通键槽|独立按HID描述符排列取前两项，验证Back特殊映射|4,096 / 0|
|R172|两路Fn与消费键调换顺序的映射锁存<br>`KeyState.h::keyboard,consumer,reports`|6种Fn消费键的有序对；先按Fn，再同时按两键，释放Fn及交换、重按|物理键按下时的映射账本，重按才重新选择|150 / 0|
|R173|六键占满时消费转键盘键的恢复<br>`KeyState.h::consumer,reports`|16种六普通键窗口×16种修饰组合；媒体Escape因满暂不可见，放开一个普通键|独立六槽优先表，修饰位来自FC板配置的公开位置|1,024 / 0|
|R174|双BLE队列部分就绪、局部溢出和重新选择<br>`BleReports.h::Inbox,nextReport`|两队局部满溢且另一队维持待决；16组1024步定序，入队/选择/清release/按两种就绪门消费|独立双deque与release账本，序号按两就绪门取最早|103,418 / 0|
|R175|BLE新增触点插入不夺走旧触点身份<br>`BleContacts.h::Decoder::update`|4个既有非连续ID的24种排列×5个新触点插入位置|旧ID继续占原槽，新增ID只能用剩余空槽|1,440 / 0|
|R176|BLE槽复用到MT2双帧释放与重按链<br>`BleContacts.h::releaseReplaced,TrackpadMT.h::InputReport::encode`|五槽全占，用全部32种替换掩码产生中间lift和最终down|独立逐槽phase：旧释放7，新按下3，持续4|437 / 0|
|R177|触摸板掌压取消发送失败后的重试<br>`TrackpadFeatures.h::Trackpad::publish`|0–11次发送拒绝、掌压未撤去，随后全抬和新按|发送确认才替换已交付快照，抬起必须先于新按|240 / 0|
|R178|触摸板Feature选择器和直接页容量合同<br>`TrackpadFeatures.h::Features::get,set`|全部9种合法选择页×开关状态×短/足容量；无效选择不改状态|独立直接页长度与选择器5字节info页|414 / 0|
|R179|触摸板D9奇偶坐标不对称边界<br>`TrackpadFeatures.h::Features::get,TrackpadMT.h::Surface`|6种逻辑X×6种逻辑Y，含奇数与有符号边界|独立LE32/LE16解码与D9跨度、Y原点转换|252 / 0|
|R180|MT2时间戳跨21位线格式回绕<br>`TrackpadMT.h::FrameClock,InputReport::encode`|五个时基×四按钮掩码×12次同毫秒重复报告|独立逻辑单调序列和21bit传输时间戳，按钮不污染|720 / 0|
|R181|直接触控满八槽时不能在抬指帧复用<br>`TouchNative.h::nativeUpdate`|255种旧满槽离开掩码并同帧引入新ID，下一帧重新准入|独立逐槽保留期与up/full/down计数|5,355 / 0|
|R182|直接触控任一跟踪手指变掌后全槽取消<br>`TouchNative.h::nativeUpdate`|1–8指的各个跟踪槽变掌；再试新按、全抬、新按|两帧取消/释放位图及阻塞需空帧解除|756 / 0|
|R183|直接触控普通抬指保留最后坐标且只发一次<br>`TouchNative.h::nativeUpdate,nativeCancel,nativeIdle`|1–8指的所有留下组合，再全抬和取消|逐槽Valid位及原坐标字节，空闲不造幽灵报告|5,626 / 0|
|R184|轴变换INT32_MIN负号饱和<br>`SensorsFixed.c::sfx_axes_apply`|全部6排列×8符号×3种INT32_MIN轴位置|64位精确数学取负并限制到int32，R95曾明确排除饱和|432 / 0|
|R185|传感器采样率正有限分类全指数<br>`SensorsFixed.c::sfx_positive`|全部256指数×5尾数代表×两符号，含非规格数和NaN|宿主IEEE float isfinite/正数判断及相邻值单调|3,833 / 0|
|R186|传感器多组轴配置末尾错误原子性<br>`SensorsFixed.c::sfx_axes_parse`|8种初始映射×8种第三组坏语法，前两组有效|三份原始字节快照，拒绝后全部不变|128 / 0|
|R187|传感器浮点日志缩放及缓冲截断联合<br>`SensorsFixed.c::sfx_milli,SensorsText.h::snt_km`|10个正常及饱和样本×32种输出容量，负零附近与两端哨兵|long double四舍五入、snprintf独立文字参照和哨兵|640 / 0|
|R188|电池循环次数在连续缺测中的保留<br>`PowerValues.h::PackCycles::update`|全部256种八次采样的可用性掩码，含0与高计数|最后一个有值样本账本，无值不改|6,144 / 0|
|R189|USB PD只读菜单压缩索引与混杂PDO<br>`PowerValues.h::decodeUsbHvcMenu`|512种七个PDO排列×七种选定索引，含零功率及未支持类型|各PDO单位按独立预期数组，RDO一基对象转压缩零基索引|21,504 / 0|
|R190|弱源告警锁存与真正恢复充电后重新计时<br>`PowerValues.h::reserve`|4种低电量×3时基×3空闲期；告警→电流归零→充电→再次放电|独立时间状态机、告警保持、充电重置及剩余时间视图|252 / 0|

### FC Wi-Fi 队列与下游 USB NCM

|轮|实际源码／风险|输入与边界|独立判据|结果（检查 / 失配）|
|---|---|---|---|---:|
|R191|Wi-Fi 普通队列保留数据容量<br>`stage/wifi-scan/wifi/y700-macos/drivers/soc/wifi/Sm8750Wifi/WifiNet.h:netOffer/netDataCapacity`|0/1/2/3/4/7/32/512 个软件槽，达到普通容量后尝试新增；下一次复制调用必须为零。|独立容量表、发布次数与环总量|573 / 0|
|R192|Wi-Fi 复制失败的发布原子性<br>`stage/wifi-scan/wifi/y700-macos/drivers/soc/wifi/Sm8750Wifi/WifiNet.h:netOffer`|3/4/8/17 槽，每个位置历经两圈，保留已有数据时复制返回失败再重试。|发布指针、占用、已入计数保持不变；重试内容与独立生成字节匹配|1,544 / 0|
|R193|Wi-Fi 流量回压恢复低水位<br>`stage/wifi-scan/wifi/y700-macos/drivers/soc/wifi/Sm8750Wifi/WifiNet.h:netQueueResume`|2–40槽满后失败重试，逐项退队经过低水位，重复恢复。|按可用容量的一半独立预测一次恢复边沿，逐步核对 stalled|3,124 / 0|
|R194|Wi-Fi 普通帧拒绝优先级<br>`stage/wifi-scan/wifi/y700-macos/drivers/soc/wifi/Sm8750Wifi/WifiNet.h:netOffer`|4个槽位规模、开启/关闭、6种长度（最小值前后与最大值边界）。|独立真值表判断 down/badFrame/full/queued，验证回调调用和统计次数|192 / 0|
|R195|Wi-Fi FIFO 混合发送与丢弃计数<br>`stage/wifi-scan/wifi/y700-macos/drivers/soc/wifi/Sm8750Wifi/WifiNet.h:netOffer/netQueuePop`|5种容量各2200步固定种子，混合普通入队/成功与失败退队。|独立 deque 维护普通帧数据、次序、最大占用与累积计数|36,690 / 0|
|R196|Wi-Fi 队列单待项唤醒边界<br>`stage/wifi-scan/wifi/y700-macos/drivers/soc/wifi/Sm8750Wifi/WifiNet.h:netQueueWake`|5种容量，每种16次空→逐步增至最多12项→逐步归空。|仅单待项时返回真；入队、退队两方向覆盖，反复绕回|1,424 / 0|
|R197|Wi-Fi 有界 drain 停止顺序<br>`stage/wifi-scan/wifi/y700-macos/drivers/soc/wifi/Sm8750Wifi/WifiNet.h:netDrain`|0–32预算与0–33停止位置，empty/blocked 两种末项。|调用数=min(预算,停止位+1)；终止依据为第一停止项或耗尽预算|4,488 / 0|
|R198|Wi-Fi 接收批次获取失败后重试<br>`stage/wifi-scan/wifi/y700-macos/drivers/soc/wifi/Sm8750Wifi/WifiNet.h:NetRxBatch`|0–31次 acquire 拒绝后连续5次成功；作用域退出。|获取失败没有 deliver/flush；成功只取一次持有并恰有一次释放|752 / 0|
|R199|Wi-Fi 接收批次全失败与释放<br>`stage/wifi-scan/wifi/y700-macos/drivers/soc/wifi/Sm8750Wifi/WifiNet.h:NetRxBatch`|1–32 次 deliver 返回失败后显式 flush 两次，再开始成功批次。|第一次释放报告无帧且只发生一次；第二成功批次作用域退出时报告有帧|656 / 0|
|R200|Wi-Fi 清队列保留历史统计<br>`stage/wifi-scan/wifi/y700-macos/drivers/soc/wifi/Sm8750Wifi/WifiNet.h:netQueueClear`|4种槽位、所有可退队数量；触发 stall 后连续clear和再次入队。|剩余帧才记 dropped，原 sent/full/highWater不变；stall归零，普通CSUM掩码保留|4,274 / 0|
|R201|USB NCM 字节环真实32位游标绕回<br>`repo/y700-macos/drivers/soc/usb/Sm8750Dwc3/Ncm.h:FrameRing`|32/64/256/1024字节环，三个接近UINT32_MAX起点，各1200步混合读写。|独立deque与实际字节占用，逐步核对空闲、帧数、peek及内容|46,800 / 0|
|R202|USB NCM 跨末尾第二片复制失败<br>`repo/y700-macos/drivers/soc/usb/Sm8750Dwc3/Ncm.h:FrameRing::putWith`|3种环长与11种切分；保留旧帧，新16字节帧第二段复制拒绝，随后重试。|旧已发布 head/frames 完全不变，旧帧及重试内容完整|165 / 0|
|R203|USB NCM 接收容量不足不消耗帧<br>`repo/y700-macos/drivers/soc/usb/Sm8750Dwc3/Ncm.h:FrameRing::get`|1–260字节帧 × 3种环起点，目标少1字节再重试。|不足时整个输出缓冲哨兵不动、帧仍在队列；足量复制保持尾部哨兵|3,120 / 0|
|R204|USB NCM 字节环精确容量<br>`repo/y700-macos/drivers/soc/usb/Sm8750Dwc3/Ncm.h:FrameRing::fits`|16/128/65536/131072 字节容量，长度含0、65535/65536边界及满环。|使用64位独立空间算式，长度上限及2字节头计入占用|48 / 0|
|R205|USB NTB16 写入余量与填充<br>`repo/y700-macos/drivers/soc/usb/Sm8750Dwc3/Ncm.h:NtbWriter`|2048–2112容量逐字节、16种初始帧大小、混合递增长度，遍历4字节对齐余数。|独立上取整/长度预算/索引表，窗口内对齐空位为0，尾部哨兵|79,281 / 0|
|R206|USB NTB16 新批次复用 writer<br>`repo/y700-macos/drivers/soc/usb/Sm8750Dwc3/Ncm.h:NtbWriter::begin/finish`|旧块1–32个数据项、5个新块单帧长度，重复使用 writer 并换容量。|新偏移从12开始；新NDP仅一项和零终止，记录旧序号不泄漏|640 / 0|
|R207|USB 配置描述符接口与端点唯一性<br>`repo/y700-macos/drivers/soc/usb/Sm8750Dwc3/UsbDescriptors.h:configDescriptor`|1–3普通端口、两种速度、附加网络开关、两种配置类型。|按接口/alternate独立解码端点数，唯一地址及512/64字节速度和尾哨兵|1,152 / 0|
|R208|USB 字符串描述符截断<br>`repo/y700-macos/drivers/soc/usb/Sm8750Dwc3/UsbDescriptors.h:stringDescriptor`|索引0–10，容量0–64，每种检查UTF-16LE、语言表及不存在索引。|独立UTF-16LE生成字节、精确前缀与尾哨兵|2,145 / 0|
|R209|USB 配置描述符有限缓冲区前缀<br>`repo/y700-macos/drivers/soc/usb/Sm8750Dwc3/UsbDescriptors.h:configDescriptor`|1–3端口、两种 speed、网络开关；4字节直到完整长度+1。|与完整序列的逐字节前缀比较，容量尾哨兵（仅检查有完整长度字段的缓冲区）。|6,534 / 0|
|R210|USB NTB16 参数序列小端布局<br>`repo/y700-macos/drivers/soc/usb/Sm8750Dwc3/Ncm.h:ntbParameters`|5种输入容量与5种输出容量，独立变化。|字节布局固定28字节，独立小端容量序列，尾部哨兵|50 / 0|

## 总收据曾拒绝一次，为什么最终通过

首次远端清洁功能树 `f85daf86ddd74263e3433c3e7e0c142731098d10` 已跑通旧门、R1–110 和新媒体探针，但新总入口只扫描 `*.log`，无法核验媒体组同时上报的编译依赖文件 `dependencies.d`，因而拒绝封存。这不是媒体行为失配。最终功能提交单独读取依赖文件，并核对探针 stdout、编译日志和依赖文件三项原始摘要；保留拒绝而不放宽条件。在新的独立目录重新获取真实远端功能提交并从头重建，未借用首次运行结果。另取实际收集器对应代码块和首次媒体记录做隔离对照：完整记录接受；依赖清单字节改变、stdout 缩短、缺少编译日志、多出未注册记录均拒绝。[1 正向 + 4 负向对照](evidence/audit210/final/collector-controls.json)不计入 100 轮业务行为。

## 复现与解读

先完整（非 shallow）克隆受测分支，检出上面的**受测功能提交**。浅克隆可能包含分支头，但旧 FC 音频/视频生成器还需要历史提交 `7fd1e81b41c9795f7cb82776fdac843db0c66813`。本次首次基线准备就出现此错误；补全同一公开分支历史后重新执行通过，没有跳过检查。七个公开输入是不可变 Git 提交，完整清单在机器摘要的 `seven_source_pins`。可在联网准备阶段以 `python3 -B y700_turnipmetal/v110/ci/host.py prepare --inputs "$INPUTS"` 准备新目录，后续只用本地源。不要选择已有输出目录或设备路径。

```sh
export CXX=g++ Y700_HOST_CXX=g++ Y700_HOST_CC=gcc
export ASAN_OPTIONS=detect_leaks=0:halt_on_error=1 UBSAN_OPTIONS=halt_on_error=1
python3 -B y700_turnipmetal/v110/ci/host.py check --inputs "$INPUTS"
python3 -B -u y700_turnipmetal/lab.py --tm110 all \
  --system101 "$INPUTS/system101" --system110 "$INPUTS/system110" \
  --graphics101 "$INPUTS/graphics101" --graphics110 "$INPUTS/graphics110" \
  --legacy "$INPUTS/legacy" --elden "$INPUTS/elden" --mesa "$INPUTS/mesa" --out "$FULL"
python3 -B y700_turnipmetal/v110/ci/host.py receipt --report "$FULL/verification.json" \
  --expect-commit "$(git rev-parse HEAD)" --expect-tree "$(git rev-parse 'HEAD^{tree}')"
python3 -B -u y700_turnipmetal/lab.py --tm110 selfcheck --stage "$FULL" --out "$TEN"
python3 -B -u y700_turnipmetal/lab.py --tm110 audit100 --stage "$FULL" --out "$PREV100"
python3 -B -u y700_turnipmetal/lab.py --tm110 audit210 --stage "$FULL" --inputs "$INPUTS" --out "$NEW100"
(cd UniToolKit && python3 -B -m unittest -v test_unitoolkit.CandidateStatusTests)
```

[逐组 stdout 和机器收据](evidence/audit210/final/new100/)与同一次全量收据绑定。`new100/raw-logs.json` 用 JSON 字符串按相对路径保存各探针原始文本和媒体编译器依赖记录（包括旧 R150 反例）。按 UTF-8 原样编码即可与 `verification.json → groups → raw_log_sha256` 核对；空编译日志仅代表无输出，不单独作为通过证据。用 `(cd y700_turnipmetal/v110/evidence/audit210/final && sha256sum -c SHA256SUMS)` 可在封存文档的提交再次检查所有归档字节。结果不能替代合法 Darwin/CF/IOKit 独立验证、目标驱动链接和实机验收。
