# R311–R510：1.1.0 候选的 200 项新增离线回归

**实质改动只有一个：修正用户态帧轨迹分析器把时间戳 0 当成「没有帧」。没有改驱动自动重试、没有测出真机帧率增长。** 在 [受测功能提交 73cb0f6](https://github.com/MrCashmere/Y700-macOS/commit/73cb0f62c2248b2f8cb4bb5c7fc03c9a7b30c89c) 的干净检出上，200 项新增契约和 310 项原有回归全量重跑；正式门 21 项正常通过、3 项按预期拒绝。缺 Apple CF/IOKit 的 1 项没有执行。未改 main、工作流或发布版本。

| 本次核验 | 结果 |
|---|---|
| 起点 | 已合并的 [0cf0a10](https://github.com/MrCashmere/Y700-macOS/commit/0cf0a10d1609b90449099c9ce27c41acef4d085c) |
| 受测 Git commit / tree | `73cb0f62c2248b2f8cb4bb5c7fc03c9a7b30c89c` / `79dcd05cb40de1d814021e12de7e60def0e47b04` |
| 新增 / 历史 | R311–510：200/200；另跑 R1–310：310/310，历史不计入新增。每个新 ID 对应一个独立条件或场景，多份断言不另算轮次。 |
| 保持兼容 | 默认源码 1.0.1/TM100，历史安装候选 0.17.1/TM03，UniToolKit 0.17.2；UniToolKit 仅 6 个只读候选状态测试，不等于全功能验收。 |
| 实验室 / Sanitizers | Linux x86_64、GCC/G++；新媒体组为 ASan+UBSan，其余新增 C/C++ 探针为 UBSan。未启用 LSan，也没有 ThreadSanitizer 的结论。 |
| 交付 | [验证摘要](evidence/audit510/summary.json) · [200 项索引](evidence/audit510/R311-R510.json) · [原始结果及日志 ZIP](evidence/audit510/host-evidence.zip) · [SHA256SUMS](evidence/audit510/SHA256SUMS) |

## 一、帧率报告的实质修复

[FrameTraceAnalyze.h](https://github.com/MrCashmere/Y700-macOS/blob/73cb0f62c2248b2f8cb4bb5c7fc03c9a7b30c89c/y700-macos/userland/bench/FrameTraceAnalyze.h) 是用户态工具的统计代码。它先累加 shown 事件，再按显示间隔计算平均 FPS 和长帧率。旧版用时间戳真假判断「之前有没有帧」：合法的零刻度既没有进入第二帧的间隔计算，又使第一帧被后来的时间戳顶替。改为判断已经观察到的帧**数目**。非零时钟起点的正常语义不变。

R319 以完全相同的三次合成显示事件（0、10、40 ms；100 Hz；严格大于 20 ms 才算长帧），分别编译运行不可变旧版和当前头文件：

| | 原实现 | 修复后 | 手算 |
|---|---:|---:|---:|
| 识别的帧间隔 | 1 | 2 | 10 ms、30 ms |
| 观测跨度 | 30 ms | 40 ms | 40−0 |
| 平均 FPS | 66.667 | 50 | 2/0.040 |
| 长帧占比 | 100% | 50% | 1/2 |

其余 19 项遥测契约覆盖同刻度两帧、超大非零时钟原点、刷新阈值等号、缓存世代替换、投票与实测频率分母、GPU fence 回收边界等。另编译运行了仓库原有 `test_bench_host.c` 作为不另编号的回归。这修的是**轨迹解读**，不是驱动上屏路径或真机性能。

## 二、为什么没有把「失败后重试」直接接进驱动

生成的 FC 普通释放 helper 会保存尚未撤掉的那一票，但可见的两处调用都丢弃返回值。R311–318 仅编译普通 helper 和内存传输替身；外层调用结果、调度、重试预算和所有者代次由明确标注的独立模型模拟。未编译执行任何设备启动函数，未修改启动、授权或签名流程。

- **短暂错误**：无关事件或重复关闭不能抢占唯一的后续处理机会；已成功关闭不再发请求。
- **持续错误**：给同一个未释放所有者连续 1,024 个模拟事件，在这个限定为最多两次的模型里只记录两次处置；达到上限仍报 pending，而不是假报成功。传输随后恢复也不能靠旧状态宣称成功。
- **R318 反例**：第 1 轮留下 MX；第 2 轮已完成清理并重新持有 CX、MX。让第 1 轮回调迟到且不核对代次，真实 helper 会对新所有者发出 **2** 次撤销，两票全失；在隔离模型中核对代次后发出 **0** 次，新两票都保留。**这不是当前驱动已有异步路径的故障报告**，而是明确的反例，说明不能把一个无所有者校验的重试定时器当作修复。
- 结论：未把该模型合入驱动。必须先有实际的所有者交接、序列化、回调取消和状态上报契约。没有实机回执，不判定 GPU / Wi-Fi 因此恢复。

## 三、200 项实际覆盖什么

| 新轮次 | 数量 | 生产源码与观察方式 | 不等于 |
|---|---:|---|---|
| R311–318 | 8 | 生成的普通释放 helper；合成传输与宿主所有者；故障/重试预算和新代所有权 | 实机的回调、时序或启动 |
| R319–338 | 20 | 实际用户态帧轨迹解码、统计和时间匹配函数；人工事件、独立算术及旧版控制 | 平板 FPS、刷新率、GPU 延迟 |
| R339–350 | 12 | 真实 OSK 策略；合成 HID 设备列表、磁吸/蓝牙/USB 交接、手动显示及辅助功能状态 | macOS IOHID/桌面可访问性验收 |
| R351–390 | 40 | 双灯亮度、面板开关、fence、FrameInfo、显示缓存回调及计数；其中 R382 用 4 个宿主线程 | 面板点亮、实际 I²C、真实缓存清理或无数据竞争的普遍证明 |
| R391–430 | 40 | 三个真实 FC 候选生成器；音频 10、相机 ISP 12、视频 18；144,140 项断言，合成采样、图像和帧，少量明确标注的 Mach/集合模型 | 声音可听、相机出图、硬件编解码、Apple 框架绑定 |
| R431–470 | 40 | 5 个真实便携头文件：渲染状态、IOSurface 导入缓存、逻辑队列、worker 策略、shader 常量请求；模拟 Host | 实际 Metal4 GPU 功能、编译器 IPC 或真实 IOSurface |
| R471–510 | 40 | 电池/充电只读遥测 20、流生命周期 10、自动旋转 7、热遥测 3；真实便携实现与合成观测 | 充电控制/实测功率、传感器硬件或系统旋转 |

例：R485 的模拟输入同时声明适配器额定 18 W、实测 5 V × 1.5 A；映射保留「额定 18 W／遥测 7.5 W」，没有将额定值冒充实测。R368 的背光重试次数只针对**同一请求序号**，并非持续新请求下的全局时间界。负向行为按明确预期拒绝才算通过；没有一次拒绝能代替一个原本未执行的真机检查。

## 四、复验及证据边界

本轮固定七个公开输入；具体提交见[摘要](evidence/audit510/summary.json)的 `pins`。以**功能提交**复验，而非最后增加报告的证据提交。新轮使用与用户相同的 `lab.py --tm110` 入口，新输出目录必须在源码/输入之外且尚不存在：

```sh
python3 -B -u y700_turnipmetal/lab.py --tm110 audit510 \
  --system "$INPUTS/system110" --out "$NEW_OUT"
# 重跑正式门、旧 310 轮、用户态 bench 及 6 项工具测试：
bash y700_turnipmetal/v110/audit510/replay_host.sh \
  "$INPUTS" "$NEW_FULL_OUT" 73cb0f62c2248b2f8cb4bb5c7fc03c9a7b30c89c 79dcd05cb40de1d814021e12de7e60def0e47b04
```

初次在 `2d5bd8b` 实跑，主机登记门正确拒绝五个未登记探针。仅在既有 PROGRAMS 清单按功能登记这五个测试；完整源发现升至 35 个，规则不变，用额外第六个未登记测试验证拒绝继续生效。旧拒绝日志、最终正向与负向日志都在 ZIP 中。没有启用 GitHub Actions。

正式门中 `fc-panel-frame-personalities` 仍然需要 Apple CF/IOKit，Linux 环境计 **BLOCKED**。没有 Apple SDK/KDK 目标链接、没有真机、没有刷机包或任何新的 Release/tag。FC 的主机证据不能自动外推到 FU 或六种配置。

ZIP 中 `new200/rows/R<ID>.json` 分别给出源路径与 SHA-256、源码身份、实际值、预期值、范围和状态；完整脚本、合成输入与逐轮检查可由功能提交复验。另保留各批次的编译/运行输出、旧轮和正式门收据。本轮只归档文本证据，不含二进制、厂商私有输入、固件或设备文本。发布版日志中工作区绝对目录已规范化；`MANIFEST.json` 同列原记录和导出版本的摘要。

| 对象 | 摘要 |
|---|---|
| 200 项索引 SHA-256 | `8dc5b477fabf3de2d6e3ffa5a0b532f1c40095e504b502a1852f99d1e46de729` |
| 正式全套 receipt SHA-256 | `33734135f70c375166f5e246b49db0b4c39ba34a94fab45d0cbaeb5a03819bbd` |
| 主机证据 ZIP | 424,394 字节；SHA-256 `ecbed407e121c47ed13d4197b0343234d2a89dad4b0cbca9d09b673958784d07` |

## 附：逐轮目录

以下每项均在同一受测功能提交实际执行。可在 ZIP 中按编号打开单轮回执查看输入证据及实际值。

- **R311** Both observed outer exits discard cleanup status; each retains a different unpaid rail in the isolated replay
- **R312** Successful close does not arm callback and duplicate close is idempotent
- **R313** Unrelated event cannot consume the pending owner budget; matching follow-up can
- **R314** Notifications before close and replayed close cannot steal the single deferred attempt
- **R315** Retry returning partial progress retains one owner and truthfully reports exhaustion
- **R316** Persistent failure under an event burst has exactly two observable dispositions and no spin
- **R317** Late transport recovery after retry exhaustion is not silently advertised as successful
- **R318** A stale deferred callback would withdraw the new episode; modeled ownership generation prevents both withdrawals
- **R319** Relative captures beginning at tick zero keep both intervals (paired immutable pre-fix control)
- **R320** High absolute tick origin preserves small inter-frame differences
- **R321** Simultaneous copy and flip remain two shown events and one zero interval
- **R322** Exactly two refresh periods is not long; the adjacent greater duration is
- **R323** Frame distribution reports lower-order empirical quantiles and the independent mean
- **R324** Mixed vote and measured frequency samples use different busy and frequency denominators
- **R325** A vote-only capture reports no measured GPU utilization but retains a requested clock
- **R326** Reused swap ID attributes submit latency to the nearest preceding submission
- **R327** When 65 submit IDs cross the 64-slot cache, the oldest is not misattributed to the next
- **R328** Evicted content still counts as shown but contributes no invented program latency
- **R329** Duplicate completion does not shift the first fence-ready timestamp
- **R330** Completed unlatched call contributes flip call time, not hardware latch microseconds
- **R331** Interleaved content generations retain their own fence-to-flip intervals
- **R332** A shown event without any preceding submission does not borrow the next one
- **R333** First-shown search excludes matching-tick events and preserves the earliest later submit
- **R334** Wrapped capture omits empty slots then time-orders surviving samples
- **R335** Exactly full first lap and partial lap differ from a wrap; unwritten tail ignored
- **R336** Recycled GPU fence excludes old retire and measures the newest preceding same-ID submit
- **R337** Retire lower endpoint is exclusive; an unrelated completed range cannot fabricate frame time
- **R338** Multi-fence retirement reports render time but withholds unverifiable overlap/tail decomposition
- **R339** USB/BLE two-keyboard removal respects manual OSK until last keyboard goes
- **R340** Composite consumer, mouse, digitizer and virtual inventory cannot mask real USB removal
- **R341** Cover serial HID lingers during Bluetooth reconnect; only actual coverage counts
- **R342** Matching only one cover ID does not exclude unrelated physical Serial keyboards
- **R343** Unknown transport with keyboard primary usage still counts, missing primary usage does not
- **R344** Last physical keyboard leaves during Switch Control; disabling it reconciles missing OSK
- **R345** Switch Control absorbs keyboard arrival; disabling it does not hide a manually visible OSK
- **R346** Switch Control can interrupt a pending auto-show; retry resumes only when it releases control
- **R347** If requested hide has not reached the observed OSK, unchanged inventory must preserve manual ownership
- **R348** Coalesced cover-to-USB handoff versus a real gap; only the observed disappearance generates show
- **R349** Already-open removal and already-hidden arrival are idempotent despite changing reason
- **R350** Two independent policy objects retain different histories; reset one does not perturb the other
- **R351** 背光读取亮度11位：低位中保留位不串入码值
- **R352** 第二灯初读失败时不写总线，保持调用方已有快照
- **R353** 双灯初态不对称，仅为熄灭的一侧补齐设置/延时/使能
- **R354** 双灯已开启时改变到满量程亮度仅改亮度字段
- **R355** 单侧旧码不同，仅更新该侧亮度，不重复点亮同码灯
- **R356** 控制已关闭但亮度及sink残留，清零且无无谓等待
- **R357** 双灯非同步关闭：仅关活动侧，等待后清两侧亮度/sink
- **R358** 全灭→最小非零码，完整两侧设置及延迟，再启用
- **R359** 已亮同码且两侧有效sink不同：零写入并保持原sink
- **R360** 模拟成功应答但未保留亮度写入：读回确认拒绝
- **R361** 模拟起始设置失败：本阶段双侧均尝试，后续亮度及使能不发
- **R362** 模拟亮度低位写失败：不发高位/使能
- **R363** 模拟一侧使能写失败：仍尝试另一侧，读回保留两侧实态
- **R364** 模拟一侧sink清理失败：另一侧仍清，整体不可报关灯成功
- **R365** 就绪/唤醒/显示开关/非零码组合完整真值表
- **R366** 亮度与开关请求的强制同步、同态与待决/失败回执组合
- **R367** 尚未就绪的同步入口不触碰模拟总线或完成回调
- **R368** 持续读取失败时maxRetries限定尝试数及单次完成回执
- **R369** 初读失败时新序号抢占旧亮度请求，停止旧重试并同步新关灯请求
- **R370** 读取失败后就绪条件被撤销，返回失败且不继续点亮
- **R371** 睡眠日志按读回可靠性与双灯状态报告，截断不越过相邻哨兵
- **R372** 面板无待决任务时非阻塞begin不改输出、同态请求不入队
- **R373** 显示任务开始前快速关/开/关请求：合并至最终期望且仅消费一次
- **R374** 唤醒途中到达新关屏：旧完成不得许可呈现，随后关屏完成
- **R375** 关屏途中到达新唤醒：旧完成不得放行，真正唤醒之后才呈现
- **R376** 唤醒途中关/开反转，最终期望同为开仍保留新任务及完成所有权
- **R377** GPU fence状态与调用结果优先级全组合、原始序号/截止时间只传一次
- **R378** GPU dispatch返回成功但未填写status，不得将该帧误报retired
- **R379** 物理点距FC原生与缩放几何、半点最近舍入、未知毫米宽度
- **R380** FrameInfo非顺序读取：实际五名称、count/mask、完整清尾与相邻哨兵
- **R381** FrameInfo越界查询在前一成功之后仍清空旧键并公布错误路径元数据
- **R382** 诊断BusyCounts四个宿主线程按原因原子递增、返回序号无丢失无重复
- **R383** 实际cachePages检查整个非连续backing及掩码外位：不因早期失配提前结束
- **R384** cacheEligibility要求精确表面模式与全有效页属性；空backing不算可跳清理
- **R385** CleanEpoch全组合：实际初始化位、原因、清理/复核/回退/屏障调用顺序
- **R386** 两个留存surface slot的cache epoch独立生命周期，失败及handoff不串槽
- **R387** 真实cachePages全清理后重新检查时页属性变化触发回退，恢复后重初始化
- **R388** 清理回退拒绝仍保留原失败原因，后续回退成功仅清当前范围
- **R389** 全backing清理失败但range成功绝不初始化，随后可重试全清理才复用
- **R390** 帧间隔直方图饱和桶不污染总数/统计，累计时长饱和后仍接纳新桶
- **R391** 音频控制通知完整64字节用户ABI映射（Mach头为现有模型）
- **R392** 麦克风与扬声器路由控件共存、命名及选择器顺序（集合模型）
- **R393** 音源控件八种逐点分配失败，无半成品、旧条目仍在（集合模型）
- **R394** 音源控件每种逐点插入失败不发布半成品（集合模型）
- **R395** 输入电平字典单声道和双声道坐标类型及范围层次（集合模型）
- **R396** 输入和扬声器增益字典两种分配失败均回滚且不变更原属性（集合模型）
- **R397** 5/10ms音频运行批次切换，HAL模数和延迟合同不变
- **R398** 输入输出独立曲线幅度与transfer字段保持不同（集合模型）
- **R399** 合法声道映射包括八声道，未用槽与无效计数输出不变
- **R400** 播放PCM合成格式序列化实际采样率、量化位宽和声道布局；仅内存
- **R401** 自适应色彩校正矩阵每一行严格保持中性灰功率
- **R402** 高ISO噪声下六个交叉颜色校正系数的软化四分步及上限
- **R403** 低噪三乘三Bayer双线性对三条独立仿射颜色平面精确重建
- **R404** 五乘五MHC高质量去马赛克在不同色相及斜率保持中性仿射梯度
- **R405** 白平衡乘法独立通道以及进入色调曲线前高光饱和
- **R406** 未校准灰场首次AWB初始化不依赖四种Bayer排列
- **R407** AWB场景变化连续30帧按独立几何递推收敛
- **R408** 暗场高模拟ISO数字增益上限2.15/3.00精确阈值
- **R409** 亮场降曝光数字增益保持0.85下限
- **R410** BGRA部分条带渲染通道顺序、alpha及未请求区域隔离
- **R411** BT.709视频亮度黑白范围、灰阶色度及行padding隔离
- **R412** 13个位置边缘保持Sigma降噪的独立加权坐标和1LSB容差
- **R413** 编码负载使用固定配置帧率且队列大小保持峰值
- **R414** 解码帧率滚动窗口过密钳480、稀疏钳30且峰值不丢失
- **R415** 视频stage1和stage2的VSP主导周期预算三倍关系
- **R416** 多会话负载非栈顺序移除仍保持引用、合计与空尾部
- **R417** 视频会话最后两序列耗尽后不再复用已关闭ID
- **R418** 无法确认清理的会话保留槽，不影响其他正常槽循环
- **R419** 同步视频正常提交、ACK和原始调用响应的唯一所有权
- **R420** 同步视频应答精确7999/8000/8001ms时间边界和单次失败应答
- **R421** 同步视频完成发送失败不得伪造ACK或成功应答，错误仍能单次返回
- **R422** 延迟异步请求的失败与主动无效化计划及真实发送结果联合
- **R423** Tile视频退出期每个非空记录必有一次回调，空槽无回调
- **R424** 早槽复用不会使新同步提交越过更旧未发布请求
- **R425** 连续普通帧输入槽选择公平且EBD归还对应token
- **R426** 非显示视频图像完成不占RAW输出槽，下一显示图像正常复用
- **R427** 视频缓冲布局16KiB对齐、4KiB活跃页面和隔离空隙（纯布局）
- **R428** 视频活跃像素遍历正确跳过Y/UV填充及平面间隙
- **R429** 四种视频解码编码矩形与显示矩形尺寸的独立边界
- **R430** 四种codec的ID/FourCC双向身份和位深策略
- **R431** same pipeline on separate render encoders keeps independent forwarding
- **R432** pipeline and depth-stencil share pointer identities but separate state and nil transitions
- **R433** multi-viewport invalidation must not invalidate scissor state
- **R434** multi-scissor invalidation must not invalidate viewport state
- **R435** cull/winding/fill interleavings preserve valid raster tuple across unsupported requests
- **R436** independent changes in all four scissor fields affect forwarding
- **R437** independent changes in all four blend channels affect forwarding
- **R438** depth bias/slope/clamp each participate in forwarding
- **R439** asymmetric stencil front/back states and symmetric override transitions
- **R440** simultaneous viewport and scissor invalidation leaves unrelated draw state cached
- **R441** imported surfaces with equal addresses but different identities stay separate
- **R442** surface relocated to another address retains a distinct import record
- **R443** same surface/address with resized byte range retains a distinct import record
- **R444** nonmonotonic host timestamp does not prematurely reclaim an orphan
- **R445** replacement buffer adopts new surface retain state and returns old object
- **R446** zero orphan budget clears only orphaned imports, not externally retained surface
- **R447** mixed count and byte pressure prefers older large orphan
- **R448** equally aged orphans under byte pressure have deterministic key ordering
- **R449** force-all flush appends to pending release list without calling retain observer
- **R450** previously orphaned surface regains retain then starts a fresh grace interval
- **R451** foreground and background winning priorities can come from different logical queues
- **R452** shared identical priority requests survive one queue removal
- **R453** destroying queues reveals remaining priority then empty defaults
- **R454** provisional logical queue priority and caller rollback restore aggregate
- **R455** foreground precedence across all valid queue pairs with background priority tracked separately
- **R456** pre-existing workers apply captured policy once and skip redundant adoption (mock Host)
- **R457** duplicate registration releases only extra thread right (mock Host)
- **R458** worker added after adoption inherits captured policy (mock Host)
- **R459** transient reference capture failure can recover on a later adoption (mock Host)
- **R460** only failed worker policy application retried, policy not recaptured (mock Host)
- **R461** full worker table rejects extra right then replaces retired slot (mock Host)
- **R462** stitched shader constant resolution sorts all declaration permutations
- **R463** identical alias declarations at same index serialize once
- **R464** indexed constant shadows named input in either input order
- **R465** highest 16-bit constant index and all value lengths preserve payload with zeroed tail
- **R466** missing required constant clears prior/partial specialization and next request recovers
- **R467** mixed packed constant bytes from resolved outputs preserve LE index and type
- **R468** serializer clears partial output for zero-length value, then valid retry produces fresh table
- **R469** specialized compiler-request buffer reuse respects renamed and unrenamed relocation layout
- **R470** versioned shader language switch from per-platform Metal 2 to common Metal 3/4
- **R471** Gauge units and half-percent rounding on an ordinary FC pack
- **R472** Pack metadata validity at inclusive voltage and capacity bounds
- **R473** Raw remaining capacity accepts specified gauge headroom only
- **R474** Gauge sign convention and signed battery mW on charge and discharge
- **R475** Model-reported online state overrides raw online in both directions
- **R476** Supervised full decision supersedes stale raw full status
- **R477** Published charge-limit reason is separate from a non-limit holding path
- **R478** Advertised contract rating expires inclusively and ignores future timestamps
- **R479** Status refresh pending suppresses stale contract and HVC menu publication
- **R480** Adapter property precedes raw USB-type fallback in displayed source kind
- **R481** Displayed QC kind recognizes reported HVDCP over a conflicting adapter kind
- **R482** Active source class and adapter hint take precedence for displayed path labels
- **R483** PD status without a decoded contract classifies only an observed sink
- **R484** Adapter rating and measured pump input power are independent telemetry values
- **R485** Raised advertised rating is not substituted for live system measurements
- **R486** Fallback adapter current and low measured source voltage remain distinct
- **R487** Missing, zero and reverse input-current samples do not invent measured input mW
- **R488** Half-mW signed rounding, measured system load and nonnegative load clamp
- **R489** Time-to-full and time-to-empty appear only in applicable charge direction
- **R490** Negative, real zero and missing cycle-count observations remain distinct
- **R491** Custom first-event deadline and single rearm limit across successive sessions
- **R492** Consumer close cancels an unsent watchdog rearm and reopen renews budget
- **R493** First event delivered exactly at watchdog deadline avoids an unnecessary rearm
- **R494** Consumer withholding send acknowledgment creates no phantom request timeout
- **R495** Disable timeout while consumer off still needs cleanup and then remains off
- **R496** Refused disable while off stays off; new consumer open clears backoff
- **R497** Error event during an outstanding disable preserves its response completion
- **R498** Nonpower-of-two retry ceiling saturates instead of overshooting
- **R499** Interleaved independent stream timeout does not interrupt healthy consumer
- **R500** Custom request timeout and retry boundary cross 32-bit uptime without wrap
- **R501** Unrelated and noncardinal readings during rotation confirmation do not update shown angle
- **R502** Another edge while a rotation is pending waits and settles after confirmation
- **R503** Touch-backend backoff delivers latest shown rotation, not stale failed angle
- **R504** Flat reading and return to manual choice edge do not clear manual hold
- **R505** Configured attached-cover force takes priority over user sensor lock
- **R506** Observation-only requests leave real confirmed rotation and interval unchanged when edge changes
- **R507** Repeated readback of confirmed angle is idempotent and not mistaken for manual rotation
- **R508** Read-only NTC resistance conversion uses exact rational units across different ADC scales and large intermediate
- **R509** NTC table interpolation at independent arbitrary resistances and out-of-table saturation
- **R510** Thermal pressure telemetry maps defined states and suppresses unknown and duplicate publications
