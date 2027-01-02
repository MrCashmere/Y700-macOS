# FC 帧时间画像：先测量，再决定是否调图形栈

这个工具不连接平板。它读取同一次开机、同一次采样产生的 GPU 与显示环文件，区分 WindowServer 负载差异和显示事件计数差异；两个不同开机时钟即使比例相同也不能配对。合成输入用于验证计算本身，不是性能测量。

1. 使用仓库内 `y700-macos/userland/bench/erhai-bench.c` 编译好的工具，对每个工作负载各产生一份 JSON：`erhai-bench trace analyze gpu.bin display.bin 165 > solid-summary.json`。若确实没有 GPU 环，第一参数写 `-`；此时不能作 GPU 归因。
2. 为各自的旧记录附运行描述。每份是独立的 JSON 文件，相对路径以它所在目录为准。下面属性是示例，不是随仓库发布的目标机测量。真实记录必须保留原始方向、窗口大小、缩放、刷新率、交互路径和系统/图形提交，固定供电、热状态、显示器；变更效果是两次采样的唯一实验变量。多次操作取分布，不把两次简单差值当因果。
3. 运行 `python3 -B y700_turnipmetal/lab.py frame-profile solid.json blur.json`。需要两种不同效果；程序检查元数据、环是否截断、刷新率和帧时间窗可比性。若无足够数据，错误退出，不填零。来源类型 evidence 是操作者的声明，不是硬件证明，也不证明内容没被编辑。

示例描述（配对的另一份使用不同 `capture_id`、`effect`、`summary`；例示值必须替换）：

```json
{"capture_id":"synthetic-a","board":"TB322FC","system_commit":"f54fbf6c","graphics_commit":"13d1782c","display":"internal","mode_hz":165,"scale_percent":100,"window_px":[1200,900],"interaction":"same drag path","duration_goal_s":10,"effect":"solid","evidence":"synthetic","summary":"solid-summary.json"}
```

支持 `solid/shadow/blur`；来源 `synthetic/device`。设备记录即使 ID/标签不同，只要摘要文件字节相同或 JSON 数据语义相同就报告“无法确立两次独立采样”，不会当作零差异测量。两个真正独立的实验也可能聚合出相同值；这不指控伪造。保留两次原始采样及操作起止标记，必要时才能区分；不同摘要哈希本身也不是独立性证明。明确标记为合成数据的相等值可用于对照。

v1（本地 FC 旧版）与 v2（S130 导出）不混配；v2 单独计 pointer-only 事件，不计入新帧，GPU retirement 的 c 只在 v2 表示 ring。若同 fence 同时出现在多个 ring 上而显示侧没有 ring 标识，拒绝该 GPU 归因。

两个结果的 `shown_event_hz` 是“已显示事件”数减一除以首末事件间隔，不包括第一个 shown 之前或最后一个 shown 之后的停顿，不是完整采样窗/硬件渲染器的每秒帧数。要得出物理设备端到端吞吐结论需另有原始采样窗口起止时间。若硬件 vsync 信息缺失则显示 null，不编造面板频率。比较器同时显示是否丢失 GPU 环早期数据，不用这类数据断言 GPU 归因。

## 500 轮复现

需要本地完整 git 历史（用固定提交生成旧版工具用于对照）、Python 3.10+、Linux C11 编译器和 pthread；不访问网络。必须在外部全新目录收集结果：

```sh
ASAN_OPTIONS=detect_leaks=1:halt_on_error=1 UBSAN_OPTIONS=halt_on_error=1 \
  python3 -B y700_turnipmetal/v120/framestudy/audit500.py --out /tmp/y700-study-fresh
```

若运行环境禁止 LSan 所需 ptrace，记下错误，再以 **新的输出路径** 将 `detect_leaks=0` 重新运行 ASan/UBSan。不得将此报告为泄漏检查通过。`rounds.jsonl` 逐场景记录参数、输入摘要、期望和实测，`receipt.json` 记录编译器、源码摘要和结果。A：5 个围栏生命周期 × 5 种退休范围 × 2 种通知 × 2 种显示方式；B：刷新率、活动/间断 vsync、显示混合；C：GPU/显示时间基准与不同显示负载；D：环绕、空槽、采样间隔；E：以正式 lab.py 子命令比较两份 C 工具的输出。每组 100 个。500 是场景数，不是修复 500 个独立缺陷。
