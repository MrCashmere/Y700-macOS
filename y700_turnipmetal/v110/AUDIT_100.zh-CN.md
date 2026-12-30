# TurnipMetal 1.1.0：第 11–110 轮独立宿主源码攻关

**结论：追加100轮独立风险假设按当前合约全部通过。本轮重放共 1,656,180 个候选路径断言、样本或事件，0 失配；实际发现并修正2项真实旧 1.1 FC 行为缺陷。**

此结论仅是指定 Linux 宿主、公开源码及合成输入的行为证据。不同子系统计数单位不同，合计并非整机兼容率、真实性能或硬件验证。原先1–10轮不计入本次100轮。全部旧证据留存。

## 1. 源码身份与可证实边界

* 分支：`astra/turnipmetal-1.1.0-integration-20261230`。
* 本轮基线为前次已封存的 `07060f097bc42a0604811cf2b9dc53de37aef4d2`（功能源码受测点 `029540e0be96ff01010861427475215bedbcef2d`）。基线与终点的实际生成头都做了固定字节绑定，不以仓库提交消息替代验证。
* 终点受测源码：[`08278132fc73`](https://github.com/MrCashmere/Y700-macOS/commit/08278132fc735c7ef20f70d40fa9c46abebcf315)，完整 tree `210b1b60b56b17012f762fc3b24d7c9936770e82`。在 GitHub 非强推保存后，重新 fetch，detached checkout，确认 clean，再从七个固定公开输入重跑。后来仅增加本中文报告与机器证据。
* 保持 main `906b98e8ef53942a0c8327462468a59d0e1dc6d0`；不更改默认1.0.1、历史0.17.1包、UniToolKit候选身份，不创建 release/tag，不激活 CI，不连接设备、不刷机、不下载或打包私有固件。
* 正式门：**21 PASS + 3 预期拒绝 + 1 Apple CF/IOKit BLOCKED**。现有24项日志再执行，源文件 stamp 66 项；之前1–10轮补充入口也重新通过。Linux 缺 Apple 目标运行时，未做 target 链接、启动链路、锁定 BL 或安装，不把阻断说成通过。额外100轮全部是可执行的宿主风险假设，而非100个底层功能硬件已就绪。
* C/C++ 原生检验已实际执行 ASan/UBSan；关闭 LeakSanitizer，未验证泄漏。GPU 多线程测试仅 CPU 竞争与排序语义，未运行真实 shader、Metal、显示或无线设备。

## 2. 分组结果

|轮号|范围|通过轮数|宿主检查数（按各自单位）|候选失配|
|---|---|---:|---:|---:|
|11–30|音频与DSP普通状态|20|490,879|0|
|31–50|显示、帧与色彩|20|387,554|0|
|51–70|Wi-Fi 与蓝牙|20|65,437|0|
|71–90|UFS、GPU 缓存与 CPU shader ABI|20|283,038|0|
|91–110|输入、传感器、只读遥测及外围逻辑|20|429,272|0|
|累计|本次增量|100|1,656,180|0|

### 新缺陷一：R51 传统 Wi-Fi 协议遥测速率取最后通告项

原生成 `WifiHtVht.h::phyMetrics` 在传统 BSS 路径用 `rates[rateCount-1]` 估算可用速率上限，而实际 `WifiWmi.h` 的普通通告解析保留接收顺序。相同合法速率集合只因数组顺序变化就可能报告较低的数值。初次真实旧码24种排列、72检查中18失配；充分扩充同场比较至142项，实际旧生成头68失配→修正后0。新的代码按正常支持速率集合求最大、保留基础位处理、2.4GHz CCK/5GHz OFDM兼容与无有效条目的既有兜底。只变更遥测**报告上限**，无新连接权限、发射、射频和实际吞吐主张。

* 旧头 SHA256 `15718c881f181977d72666be0500c4ab2ed8501983402143bbddebd0223a446d`
* 新头 SHA256 `631a58eb668b8af759c5e0cec32cb38730fd3a5775a3488e99a2615db2eaaaef`
* 改动在 `v110/wifi/run.py`，真实 `--tm110 wifi` 内编译 `radio51_60.cpp` 的第51轮同组证据。Wi-Fi 扫描后续生成入口仍识别新旧相关头文件精确摘要，历史 R1/2 使用独立保留的原始依赖；未篡改历史日志。原 c475 的 500 检查仍46错，候选500/500。

### 新缺陷二：R77 Memoryless 缓冲池并发时间戳逆序时的下一次过期时间

缓存归还函数在进入 mutex 之前采样默认 `Clock::now()`，实际入锁顺序与时间戳不必一致。旧 `MemorylessPool.h::nextDelayLocked` 用容器首项时间，若时间2000的条目先于1000的旧条目写入，下一次到期延迟会错误多1000ms。在固定四个 trim 时刻的16项真实旧 FC8 断言中，4项失配；修正后16/16。最小改动在 v110 formats materialize 的后置补丁 `storage_memoryless.patch`，使用 `std::min_element` 选择实际最早时间戳，不改容量策略、锁机制、正常计时器接口或 v100。旧 memoryless fixtures、正常 FC8 formats、hazard 一并重跑。只证明预计过期调度更正确，没有实测内存占用改善或帧率改善。

* 旧头 SHA256 `9927ee0d7d4a05527afc1d7bd4e36ff1e9e41bdcb24d2a58bb49e892fecae9c6`
* 新头 SHA256 `0271f8da3a6a3303eec636428d611460f81be3dd480f8a942786734c9a1ff151`

### 三个额外非生产时钟回退反例，不隐藏也不冒充 Bug

R91、92、106 的合成逆行时间分别产生36/72、24/48、9/18失配；这138次是额外的非合约边界探针，**不计进**上表 1,656,180。生产调用链已查证：
* R91：SensorsStream 本地到达时间 → Sm8750Sensors ssNow/nowMs → mach_absolute_time（不是 SSC 事件传入时间戳）。
* R92：sm8750-rotated CLOCK_UPTIME_RAW → AutoRotate par_step → ps_rotation_step。
* R106：ErhaiPower uptimeMs (mach_absolute_time) → sample/publish → PowerSource apply/reserve；afterWake 清状态。
当前三个真实调用者均传单调本地时间，因此回退不符合现有生产约束；保留额外失配和实际调用路径 SHA，不宣称新生产漏洞或已修故障。

## 3. 逐轮源码、输入、对照与结果

以下每轮都是不同风险假设；不是对一条断言重复计数成轮。机器日志保留完整源依赖 SHA-256 与测试文件摘要；为便于阅读，表格源码列仅给出主要文件名，精确仓库/生成路径见逐轮 JSON。独立参考模型、合法负例和故意非合约反例与历史实际失败分别明确。

### 11–30 音频与DSP状态

|轮|风险面与主要源码|实际输入|对照合同|检查|失配|
|---|---|---|---|---:|---:|
|11|环形写入只覆盖指定帧<br>`AudioTiming.h`|1–7680 帧环，1/2/4声道，跨末尾或多圈；哨兵边界与完整预期数组|0 disagreements; not a historical fault or performance claim|420|0|
|12|环形读出保持源和目标尾<br>`AudioTiming.h`|五种环长度含原生7680，三种声道与跨界读，源不动且尾哨兵不动|0 disagreements; not a historical fault or performance claim|450|0|
|13|播放消费后精准清零<br>`AudioTiming.h`|四种环长度、不同起点/长度/声道，重复清零幂等并保留区间外样本|0 disagreements; not a historical fault or performance claim|360|0|
|14|输入级别两种浮点标量编码<br>`AudioControl.h`|65个精确二进制分数（含0/1），Float32/64位模式独立数值舍入；负数、>1和无穷拒绝|0 disagreements; not a historical fault or performance claim|136|0|
|15|输入输出音量和静音的独立整数合同<br>`AudioControl.h`|0–129整型区间、输入/输出控制与各自property keys、输出拒绝Float64|0 disagreements; not a historical fault or performance claim|395|0|
|16|DSP接收环的满队列回压与重用<br>`AudioRecovery.h`|容量1/3/8/17各1024步，独立deque对照次序、满计数、清空|0 disagreements; not a historical fault or performance claim|9,855|0|
|17|链路边沿事件计数回绕<br>`AudioRecovery.h`|四个初始down计数含UINT32_MAX，每个256次三连相同状态和反复连接/断开|0 disagreements; not a historical fault or performance claim|2,048|0|
|18|fatal报告序号绕回的链路恢复时序<br>`AudioRecovery.h`|三个fatal计数含回绕，故障后32次同链路健康样本不恢复，实际下线/上线后才允许Back|0 disagreements; not a historical fault or performance claim|111|0|
|19|不确定关闭的旧映射账本<br>`AudioRecovery.h`|三组handle，8类清理超时/已断链/undo拒绝组合，再模拟新会话reset|0 disagreements; not a historical fault or performance claim|72|0|
|20|放大器就绪重试仅针对实际本地故障<br>`AudioRecovery.h`|ArSeqOk..ArSeqErrAnswer 0–7，共8种枚举值与undo计数组合，模拟探测成功/失败/再次成功|0 disagreements; not a historical fault or performance claim|72|0|
|21|输出空间不足不抢占PCM周期槽<br>`AudioSequence.c`|播放/采集，八种深度，零容量构包错误后逐字节比较原pump状态及普通提交满载|0 disagreements; not a historical fault or performance claim|264|0|
|22|周期超时计时器32位回绕<br>`AudioSequence.c`|播放/采集，五个时钟起点含回绕、4种迟限；精确边界和完成后不再超时|0 disagreements; not a historical fault or performance claim|280|0|
|23|连续采集短帧统计跨槽复用<br>`AudioSequence.c`|8种相位，32次合法PCM返回；独立累加最小最大样本字节/偏移及短/空次数|0 disagreements; not a historical fault or performance claim|776|0|
|24|乱序PCM完成仍尊重下一个循环保留槽<br>`AudioSequence.c`|2–16槽及每种深度，256步确定序列；独立占用账本对照所有槽|0 disagreements; not a historical fault or performance claim|475,373|0|
|25|DSP普通过程错误仅退还槽不计成功<br>`AudioSequence.c`|播放/采集；4种非零状态，同队列其他周期正常完成|0 disagreements; not a historical fault or performance claim|64|0|
|26|待决本地动作取消后才反向回滚<br>`AudioSequence.c`|1–7次待决返回，取消后不继续之后的步骤；核查精确回调顺序|0 disagreements; not a historical fault or performance claim|42|0|
|27|待决反向动作失败仍执行更早清理<br>`AudioSequence.c`|1–7次待决undo，模拟普通本地失败，确保本动作只退出一次并继续前一步|0 disagreements; not a historical fault or performance claim|49|0|
|28|部分成功的local启动失败仍回滚该动作<br>`AudioSequence.c`|三个合成本地步骤，中间失败，检查失败步、回调序及错误账本|0 disagreements; not a historical fault or performance claim|3|0|
|29|正常停止逆序且重复调用无副作用<br>`AudioSequence.c`|1/2/3局部步骤正常结束；每种32次重复timeout/abort/next，回调记录不再变化|0 disagreements; not a historical fault or performance claim|102|0|
|30|等待DSP答复时链路丢失只清理本地<br>`AudioSequence.c`|合成DSP构包成功，等待中/超时后断链，验证不发远端undo而本地已建步骤释放|0 disagreements; not a historical fault or performance claim|7|0|

### 31–50 显示与帧色彩

|轮|风险面与主要源码|实际输入|对照合同|检查|失配|
|---|---|---|---|---:|---:|
|31|EDID DTD 高位字段与同步位<br>`DpEdid.h:parseEdid,appendDtd`|三组宽和高、跨字节 porch/sync 高位、8 种同步极性/隔行组合|独立 DTD 编码，逐字段 DpTiming 等值。|144|0|
|32|EDID 厂商及物理尺寸<br>`DpEdid.h:parseEdid`|有效 PNP 字母组合、产品编号、含零/非零尺寸、EDID 1.3/1.4|独立 PNP 三字母/LE16/毫米换算；单边为零不得误报尺寸。|1,944|0|
|33|DisplayID Type I/VII 时钟单位和 RGB 能力<br>`DpEdid.h:parseDisplayId,appendDisplayIdTiming`|3 个时钟、3 revision、Type I/VII、420 标记；合成校验和|10 kHz vs 1 kHz 时钟编码；Type VII rev2 420 单独标记，逐字段解码。|144|0|
|34|CTA 原生 VIC 及重复声明<br>`DpEdid.h:appendSvd,parseCta`|8 个基础/扩展 VIC 各三次声明、native 标志|原生标志只适用于 VIC 1–64；同一 VIC 只生成一个 timing。|32|0|
|35|420-only 声明不扩张 RGB 菜单<br>`DpEdid.h:parseCta、Y700Dp.h:filterModes、DpExternalModes.h:buildDpExternalModes`|6 个 UHD VIC，420VDB 独有与额外 RGB SVD 两种正常 EDID|有/无 RGB SVD 的成对对照；RGB565 是存储格式而不是转换许可。|36|0|
|36|外屏 refresh16_16 精确取整<br>`DpExternalModes.h:buildDpExternalModes`|6 个像素时钟 × 4 水平消隐 × 3 垂直消隐|long double 独立有理数 nearest 舍入；检查 back porch。|216|0|
|37|模式 ID 重用须匹配完整时序<br>`Y700Dp.h:select`|两种 porch、两个排列；确切、ID 改变、极性改变、porch 改变|同 ID 但不同 timing 的负例不得选择。|10|0|
|38|初连基准 VIC16 与无 VIC16 回退<br>`Y700Dp.h:select`|4 个时序全部 24 排列；有/无标准 1080p60|与顺序无关的基准偏好及近 60Hz 单像素优先。|52|0|
|39|失败模式仅隐藏完全相同 raster<br>`Y700Dp.h:Menu::finish,queue,begin`|新连/原连、同 ID 旧/新 timing 的交叉组合|实际状态机；同一失败时序被拒，不同 raster 或新连恢复选项。|34|0|
|40|短失锁与物理拓扑变化的有界等待<br>`DpRelock.h:waitStable`|17 个健康恢复时刻 × 在场状况；世代失效与拓扑变化回调|独立 2/15 个等待窗口计数，拓扑或世代失效必须放弃。|294|0|
|41|S31.32 色彩矩阵编码兼容<br>`DpuPcc.h:decodeS3132`|九位置 × 七幅值、正数/补码/可选 sign-magnitude|long double 最近舍入；严格补码路径拒绝旧 sign-magnitude 表示。|225|0|
|42|有符号色彩矩阵乘法和饱和<br>`DpuPcc.h:multiply`|3600 组确定性 ±4 Q16.16 矩阵、精确半步、三组限幅|独立 dot product 求和/除法最近舍入与上下限比较，包含负半步。|97,200|0|
|43|Gamma 复制曲线白点拟合<br>`DpuPcc.h:fitGamma`|三参考通道、三曲线形状、四幅度比例、零表或不等比例/非单调曲线|整数可整除缩放基准，非白点曲线拒绝；不模拟 HAL。|363|0|
|44|PCC S3.15 量化符号<br>`DpuPcc.h:pccWords`|全部 −1024…1024 与 ±4 饱和附近值；允许/禁止负系数|独立最近舍入、18bit 补码、饱和及负值钳制计数，而非色温测试。|45,320|0|
|45|面板缩放跨 seam 全局采样相位<br>`DpuScale.h:axis`|7 种合法 source 宽 × 9 切分位置（含极窄切分）|根据 ROI+fetch+preload 独立还原全局采样坐标，比较两边相位与抓取边界。|462|0|
|46|QSEED LUT 轴向阈值选择<br>`DpuScale.h:lutRow`|九组倍率门槛的前/中/后，两个方向全组合|独立有理数阈值列表 upper_bound；交换横纵轴不变。|2,048|0|
|47|FC 全宽光标单 DMA4 映射及裁剪<br>`DpuCursor.h:plan`|12 个 X × 7 个 Y × 3 个 glyph X 偏移 × 2 个 glyph Y 偏移，32×23 光标|FC panel.py 生成单光标面，独立逐像素枚举，跨桌面 seam 不重复/截断且第二光标面保持 inactive。|238,328|0|
|48|光标 stage/pipe flush 请求转换<br>`DpuCursor.h:flushMask`|六种屏内/边缘/屏外位置前后交叉、dirty/地址变化/初始状态|stage 显隐与普通像素重绘两类必要掩码；不提交硬件寄存器。|288|0|
|49|帧间隔分布的百分位与 band<br>`DpuCadence.h:Hist::add,pct,bands,clear`|覆盖 250µs 分桶边界、长时溢出桶、发布 band 切点并清零|对原始样本排序与统计；不主张帧率或性能提升。|76|0|
|50|双路刷新计数差与休眠时间窗<br>`SleepScanout.h:measureRateGate`|4 个帧差 × 3 起始计数 × 4 时基（含 U32 wrap 与无单调增量），两种 gate 关闭|抽象计数读回、独立微秒速率换算；关门停止后续读，不访问实际时钟。|338|0|

### 51–70 无线与蓝牙

|轮|风险面与主要源码|实际输入|对照合同|检查|失配|
|---|---|---|---|---:|---:|
|51|Wi-Fi 传统速率会否随列表顺序漂移<br>`WifiDot11.h、WifiHtVht.h、WifiWmi.h`|24 种合法排列；固定 CCK/成员选择器/空列表；两频段合法 rate vocabulary 与关联 offer 上限对比。|真实旧生成头、真实候选头，以排序无关的最大可用速率、独立关联 offer 和兜底值对照。 历史 68/142 错，候选 0/142 错|142|0|
|52|HE 宽频空间流与报表速率<br>`WifiHe.h、WifiHtVht.h`|20/40/80/160 MHz × 1/2 NSS × 3×3 对端收发速率代码。|独立 HE tone 数及 MCS7/9/11 符号速率整数算式，0.8us GI。|72|0|
|53|HE MCS 空间流前缀<br>`WifiHe.h`|0..65535 步长17 的 MCS map × 0..8 链。|从全不支持位图开始，逐流降位并在首个缺口停止。|34,704|0|
|54|HE/VHT 主80 MHz中心几何<br>`WifiHe.h`|两组160 MHz中心 × 八个20 MHz主信道，传统与现代编码；6组80 MHz中心 × 21个偏移。|20 MHz 四子信道的±10/30 MHz几何，160 MHz两个80 MHz中心相差80 MHz。|158|0|
|55|VHT 广告能力取舍<br>`WifiHtVht.h`|4096 个确定的32位能力样本及缺省0。|独立保留掩码，对保留 MPDU 代码和接收 STBC 作规范化。|4,097|0|
|56|Wi-Fi 空白扫描不清空缓存<br>`WifiWmi.h`|先记录两个 BSS，128 个空扫描轮次，再加入一个可见网络。|无帧查看 count/roundFrames；首次有观测才按年龄淘汰。|257|0|
|57|Wi-Fi 缓存保留已连接网络<br>`WifiWmi.h`|keep 阈值2..5、三个已连接候选、三个 suspect 候选、逐轮老化。|按 ID 集合维护独立成员与 age，逐轮核对 count 和保护项。|252|0|
|58|Wi-Fi 满容量淘汰次序<br>`WifiWmi.h`|容量2、keep on/off、两个老化模式和同轮、4个新候选强度。|独立选 victim 及严格信号/年龄比较；查计数和成员。|60|0|
|59|HE PPE IE 布局<br>`WifiHe.h`|2种带宽、4种 NSS 前缀、15种 RU mask，生成合法 IE 后解析。|独立 RU 数与 length 算式、固定 little endian MCS 偏移、尾标和解析结果。|480|0|
|60|Wi-Fi 隐藏名合并与改名<br>`WifiWmi.h`|SSID 长度1..32、空/全零隐藏、beacon/probe/弱观测、显式改名。|按事件比较独立期望 SSID、强度、beacon/probe 次数及表长。|192|0|
|61|Bluetooth H4 ACL 编码长度与对齐<br>`HciH4.h`|5 handle、5 flags、6种普通 payload长度直到2064。|独立拼接 wire 字节、缓冲区末端哨兵、短容量保持原值。|450|0|
|62|Bluetooth H4 混合包类型及 IBS<br>`HciH4.h`|混合 command/ACL/SCO/event/ISO/独立 IBS，穷举交替两种 chunk 切分。|固定完整 packet 列表与事件数/字节计数。|7,690|0|
|63|Bluetooth H4 断开后清空半包<br>`HciH4.h`|所有 ACL 半包前缀 × 下一合法事件各个分片尺寸。|只允许新事件出现；比较 packet/bytes/idle 的独立值。|168|0|
|64|Bluetooth HCI 命令状态/完成字段<br>`HciH4.h`|5普通命令、4 credit、3 status、3返回参数长度。|独立构造标准事件头及返回段，核对字节指针和类型判定。|540|0|
|65|Bluetooth TTY 读缓冲与关闭语义<br>`Sm8750BtTtyState.h`|开/关、closing、五种 boot、blocking/nonblocking、四个 rx_len。|按优先级独立状态表核对 READY/BLOCK/ERR 与 errno。|160|0|
|66|Bluetooth TTY 写容量与等待<br>`Sm8750BtTtyState.h`|开/关、closing、三种 boot、blocking/nonblocking、容量 1/64/1024、合法已占用和请求量。|使用 64 位加法的独立容量判定与错误状态表。|1,152|0|
|67|Bluetooth TTY readiness 与错误唤醒一致性<br>`Sm8750BtTtyState.h`|开/关、closing、5 boot、3接收尺寸、4发送占用、读/写判定。|跨函数关系：select ready 等价于 read_step/write_step(need=1) 不再阻塞。|480|0|
|68|Bluetooth 回复环形队列<br>`ErhaiBtHciShim.h`|4种发送步长×4种接收 quota，各320 次确定状态操作。|独立无界 vector/已交付前缀账本，检查每批数据与队列长度。|11,968|0|
|69|Bluetooth LE 扫描窗口长度转换<br>`ErhaiBtHciShim.h`|7 interval×6 window×4 dup code×初始 active on/off。|独立最小/窗口关系、wire little endian、disable→params→enable 的合成完成顺序。|2,184|0|
|70|Bluetooth LE 转换中无关事件与拒绝<br>`ErhaiBtHciShim.h`|初始活动/非活动，所有可达拒绝阶段，delivery limit1..7。|固定无关 event、合成拒绝、期望 active 和唯一回执。|231|0|

### 71–90 UFS与图形

|轮|风险面与主要源码|实际输入|对照合同|检查|失配|
|---|---|---|---|---:|---:|
|71|UFS 请求表 entry→slot 对应<br>`UfsAsyncQueue.h`|2/4/8/16 槽，以 2s 映射至普通非重叠请求表位，乱序完成，混合 OCS|按原 slot 的 OCS/回调状态和唯一次数独立核对|388|0|
|72|恢复准备窗口中的普通新请求<br>`UfsAsyncQueue.h`|恢复 prepareRequeue 锁外回调中提交新 slot，两个 entry 偏移，已有两槽|按先前/新增请求的 prepared、held、requeued、完成次数区分|108|0|
|73|恢复失败的请求归属与 live 状态<br>`UfsAsyncQueue.h`|停止/未停止×超时/普通 fatal 软件原因，已有及期间新增的直接/回调请求|旧请求的原失败原因和仍 live 标志、新请求的不同归属与不可继续提交|152|0|
|74|设备耗时与延迟回调的统计边界<br>`UfsAsyncQueue.h`|直接等待+延迟回调，同 IRQ，两组延时各取零/1/大于1|设备时间算两命令提交到 IRQ 之和，callback latency 仅计延迟回调并不重复入账|243|0|
|75|CPU QoS hold 失败后恢复<br>`UfsCpuQos.h`|相继 1–8 次正常拒绝 hold，下一次可用，2tick/us，普通请求退场|拒绝不产生成功租约、下一次获取；单次最后退场 arm 和释放正确记账|268|0|
|76|CPU QoS quiesce 与恢复时在途计数<br>`UfsCpuQos.h`|1–8 个普通命令跨软件 quiesce/resume；陈旧定时器及重复状态调用|quiesce 一次释放、不继续 hold；resume 恢复一个租约；定时器不重复释放|312|0|
|77|Memoryless 缓冲池逆时间入列后的最早到期<br>`MemorylessPool.h`|两次给还分别采样 2000/1000ms，但先新后旧入锁；4 组 trim 时间|独立绝对 expiry=16000ms；对旧真实 FC8 头逐字节重放，非构造 mutant 历史 4/16 错|16|0|
|78|pipeline variant 内存不足与编译拒绝语义<br>`PipelineVariants.h`|每组 1–8 次 nullopt 暂时失败、已完成指针、engaged nullptr 拒绝|空 optional 可重试；编译拒绝必须缓存；不同 key 不互相污染|84|0|
|79|pipeline variant 同 key 并发选出唯一结果<br>`PipelineVariants.h`|12 次真实 4 主机线程 barrier 同时进入 maker；各返回不同普通指针|同一 key 的所有并发调用取得同一决胜结果，后续缓存命中；不锁住 maker|60|0|
|80|retirement 资源 newest 不包含已完成或拒绝工作<br>`Retirement.h`|16 种八个任务的普通零值拒绝模式；逐值完成、三种资源|独立串行表及继承前序 value 的拒绝任务，核对已完成顺序和三资源最大待完成值|896|0|
|81|shader 稀疏 buffer/stride 记录<br>`shader_abi.h`|固定 seed 1024 组 buffer+stride 稀疏位图（31 slot）|逐位枚举分别累加 8/4 字节，核对真实 offset/记录末端|24,815|0|
|82|shader texture 两个 64-bit bank 的连续记录<br>`shader_abi.h`|固定 seed 512 组双 64-bit texture mask，逐一遍历 128 slot|逐位置遍历独立累加，验证 63/64 边界与高半 bank 前缀|66,048|0|
|83|shader sampler/共享内存/coded 区段不重叠<br>`shader_abi.h`|400组含恒定 sampler 高位、稀疏 threadgroup、动态 stride 和 coded texture|独立逐项字节账本：4-byte sampler/共享内存/stride 与完整 TextureCodes|26,800|0|
|84|shader 间接命令表和直接记录语义<br>`shader_abi.h`|800 组正常 buffer、stride、grid 和共享内存位图|ofCommands 后独立验证 16-byte buffer 表、stride、grid 所有权及保留资源|52,800|0|
|85|shader 尾部 Grid/PassArguments/Tessellation 对齐<br>`shader_abi.h`|20×12 个前缀长度×5种尾部记录（无、grid、positions、tiles、tessellation）|按 4/8 byte ABI 边界计算预期大小和 offset；核对类型字节数|3,600|0|
|86|两视图 layer/viewport ID 编码<br>`shader_abi.h`|全部 2048 layer×16 viewport，双视图互补字段|按两个 16-bit 半字独立解析层、viewport 和 valid bit|98,304|0|
|87|shader 函数句柄字节语义<br>`shader_abi.h`|16 个普通名称，ASCII/UTF-8/空名；Python 独立生成 golden|Python 无符号模 2^64 的 FNV-1a 后混合与低值保留字段对照，不声称无碰撞|48|0|
|88|纹理 descriptor ID 与 writable level 间距<br>`shader_abi.h`|六基槽×六间距×1–12 mip；全部合法小索引|解码 ID 两半，以累积固定间距列出逐级普通写 descriptor 槽|6,048|0|
|89|draw command 记录布局的继承组合<br>`shader_abi.h`|4×4 合法 buffer 数×16 pipeline/buffer/stride/patch 组合|独立几何字节账本：header/表/绑定/stride/draw/tail 的字段和长度|1,024|0|
|90|dispatch command 记录布局及动态表对齐<br>`shader_abi.h`|0–31 threadgroup buffers×4个普通 buffer 数×继承或不继承|按结构大小、共享内存字和末尾字段计算 16 字节对齐，检查独立表位置|1,024|0|

### 91–110 输入与外围

|轮|风险面与主要源码|实际输入|对照合同|检查|失配|
|---|---|---|---|---:|---:|
|91|姿态候选稳定期跨32位毫秒边界<br>`SensorsOrient.c、SensorsOrient.h`|6个重力方向×3个接近2^32ms的起点；第249/250ms判定|以公开250ms阈值和6种方向为独立参照|54|0|
|92|显示旋转策略两级计时相互约束<br>`ErhaiSensorsBoard.h、board.toml、Sm8750DspMemory.h、SensorsPolicy.c、SensorsPolicy.h、board-header.py`|四边×三组64位时间起点；先600ms稳定后再次请求，检验1000ms最小发布间隔|独立期望时间线与角度表|72|0|
|93|采样率比值恰在两个浮点值中点<br>`SensorsFixed.c、SensorsFixed.h`|6种2的幂分母×8192个精确半途分子，奇偶尾数交替|二进制偶数尾数整数参照|49,152|0|
|94|气压定点换算精确舍入<br>`SensorsFixed.c、SensorsFixed.h`|有符号半途点及其相邻float；300–1100hPa每1/8hPa及相邻float|long double独立算术，逐点严格比较而非旧测试±1容差|91,206|0|
|95|轴变换与逆变换保持三分量<br>`SensorsFixed.c、SensorsFixed.h`|所有6个排列×8个符号组合；每种195组非饱和值|数学逆排列及符号逆变换|9,408|0|
|96|触摸屏坐标独立缩放/量化单调性<br>`TouchBoard.h、board.toml、TouchScreenHid.h、board-header.py`|9个坐标轴长度，包括横竖长短边、单位长度和两端外侧；逐点遍历|64位归一化除法+单调性|127,998|0|
|97|键盘HID输入、输出及消费键报告宽度独立解码<br>`HidReports.h`|实际短项描述符全部字段，报告ID5/6、输入64/32bit、LED输出8bit、其他ID不存在|独立HID短项扫描器与键盘/LED规范字段|268|0|
|98|键盘接驳失败后需新分离证据才重臂<br>`CoverAttach.h`|25种高电平连续样本数×24种低电平样本数；每轮先30个低样本|根据20次重检分离/6次正常连接阈值建期望|32,700|0|
|99|触摸板批报内交叉重复触点不得丢失抬指<br>`PogoContacts.h、PogoProtocol.h`|1024种五记录序列，两个slot交替按下/抬起，比较发布快照及保留坐标|独立两槽快照与过渡账本|2,048|0|
|100|触摸板手动停用跨周期保存/断开清空<br>`CoverAttach.h`|4^6个断开、开启、关闭、未知状态序列；每步遍历awake/已发送组合|布尔偏好状态机|98,304|0|
|101|触控笔HID有效位、压力、倾角和LE字段<br>`StylusHid.h、TouchRotation.h`|32种开关组合×7压力等级×7倾角，含边界值；十字节编码/解码和容量尾端|HID字节字段独立参照及编码解码契约|12,544|0|
|102|笔传感器到旋转面板坐标/倾角方向一致性<br>`StylusHid.h、TouchRotation.h`|5×5位置×0/90/180/270°，统一长宽归一化矩阵|独立单位正方形旋转、缩放及带符号向量|200|0|
|103|触控旋转angle跨线程提交边界<br>`TouchRotation.h`|600轮两线程同步发布；每次仅frame线程更新shown，按接触时点检查计数|按确定性同步时间线独立计算最新角度和变化数|1,200|0|
|104|电源键在唤醒重置后丢弃暂挂报告<br>`HidReports.h、PowerKey.h`|两种hold策略×三种按住时长×8种键掩码，重置前后验证不会虚构短按|对公开reset契约逐状态检查|336|0|
|105|电池估计时间尚未可用及分钟饱和哨兵<br>`PowerValues.h`|已知/未知×11组分钟量级×65个半分钟邻值|独立四舍五入及65535未知/65534最大区分|1,430|0|
|106|弱源持续放电告警需满30秒并跨32位边界<br>`PowerValues.h`|三个低电量百分比×三组64位时间起点；起点、29999、30000ms|独立报警门槛与持续时间模型|27|0|
|107|解码混合异步/同步准入FIFO不得越过尚未发布队头<br>`VideoStreamState.h`|32种五AU异步暂挂组合；按序发布并走submit、EBD、no-output、retire|队列接受次序独立参照及输入token回收|1,472|0|
|108|同步视频完成发射/ACK/超时时序下唯一所有者<br>`VideoStreamState.h`|send/ACK/超时/成功回复共16种组合，重复发射与第二回复|独立完成事件顺序和8000ms上限模型|88|0|
|109|解码NV12/P010线性双平面布局独立校核<br>`VideoGeometry.h、Sm8750VideoCaps.h`|4codec×2depth×6宽×6高, 包括native形状；验证stride、UV起点和4KiB总长|独立行对齐/色度高度和容量公式|540|0|
|110|解码几何重配置失败时旧字段不得残留<br>`VideoGeometry.h、Sm8750VideoCaps.h`|3codec×5depth×5宽；先构造有效1920×1080再重配置|契约独立成功/失败判定及字段清零|225|0|

## 4. 离线复现与证据封存

在上述受测源码提交建立干净检出，准备七个本地公开源码 Git 输入；完整固定对象见 `v110/ci/host.py` 及 full receipt 的 `source_inputs`。以下为此次实际使用的完整入口顺序；输出必须是不存在的外部目录。

```sh
export CXX=g++ Y700_HOST_CXX=g++ Y700_HOST_CC=gcc
export ASAN_OPTIONS=detect_leaks=0:halt_on_error=1 UBSAN_OPTIONS=halt_on_error=1
python3 -B y700_turnipmetal/v110/ci/host.py check --inputs "$INPUTS"
python3 -B -u y700_turnipmetal/lab.py --tm110 all \
  --system101 "$INPUTS/system101" --system110 "$INPUTS/system110" \
  --graphics101 "$INPUTS/graphics101" --graphics110 "$INPUTS/graphics110" \
  --legacy "$INPUTS/legacy" --elden "$INPUTS/elden" --mesa "$INPUTS/mesa" --out "$FULL"
python3 -B -u y700_turnipmetal/lab.py --tm110 selfcheck --stage "$FULL" --out "$TEN"
python3 -B -u y700_turnipmetal/lab.py --tm110 audit100 --stage "$FULL" --out "$AUDIT"
python3 -B y700_turnipmetal/v110/ci/host.py receipt --report "$FULL/verification.json" \
  --expect-commit 08278132fc735c7ef20f70d40fa9c46abebcf315 --expect-tree 210b1b60b56b17012f762fc3b24d7c9936770e82
(cd UniToolKit && python3 -B -m unittest -v test_unitoolkit.CandidateStatusTests)
```

100轮总入口在真正完整收据后才开始，按5个组装载执行新原生探针。每组可单独运行 `audit100/audio.py`、`display.py`、`radio.py`、`storage.py` 或 `input.py` 的 `--stage ... --out ...`，适用于开发定位而非最终全量收据替代。共享的大型源依赖/编译上下文在总收据 `shared_context` 中按 canonical JSON SHA256去重引用；每轮保留自身测试语义、合法输入与独立结果。测试环境实际为 {'cc': {'target': 'x86_64-linux-gnu', 'version': 'gcc (Debian 14.2.0-19) 14.2.0'}, 'cxx': {'target': 'x86_64-linux-gnu', 'version': 'g++ (Debian 14.2.0-19) 14.2.0'}, 'python': '3.12.16'}。

|文件|用途|SHA256|
|---|---|---|
|[full/verification.json](evidence/audit100/final/full/verification.json)|实际终点全量、24份原始执行日志和源身份| `023559e5b40c6420c7eac03a62b9cd12e226f34bab03cafce215fcb5723dae15` |
|[ten/verification.json](evidence/audit100/final/ten/verification.json)|先前 R1–R10 重跑结果| `e8b3754905dfa0700cafa1f98de179c94a6b5c29a70cc4564e1e99be9e726282` |
|[verification.json](evidence/audit100/final/verification.json)|本次 R11–R110 逐项真实执行收据| `964f8dc65a86b9bd2cb154e12f799ebec07ea8ffc8b7080e2765d1b31e295081` |

此前各阶段的5份原始独立组收据仍在 `evidence/audit100/batch-*.json`，每份区分当时已生成的 FC 参考与单独再生成的修正结果。旧 `evidence/full-v3`、`evidence/selfcheck10` 未覆盖。额外将真实生成的两个 Wi-Fi 子收据与终点全量日志逐字节一致性核对，防止误读分离阶段。对照枚举 R20 的数值范围为 0–7（8种）。阶段元数据的一处数量描述不影响实际遍历的源码或72个断言。终点收据重新与源码 Git tree 比对、日志摘要逐一扫描，当前 checkout 未改变源码。如需仅核对已保存的证据文件（不是重跑），进入 `evidence/audit100/final` 并执行 `sha256sum -c SHA256SUMS`。

## 5. 不可越过的验收阶段

宿主行为证明不代表 TB322FC 实机、TB322FU、任意 SKU、Apple kernel/driver/系统链接、内核设备、签名或启动链路已经验证。10-bit 与异步 present 仍是独立的条件性 host-only实验；显示器协商、实际输入设备、扬声器/麦克风或录音、真实 Wi-Fi/BT、真实 GPU、真实充电与存储吞吐、外设的完整连续运行均未验证。未改版本默认、未发 release 或镜像。本阶段余下工作必须由相应合法真实平台证据完成，不将本报告误用为装机承诺。
