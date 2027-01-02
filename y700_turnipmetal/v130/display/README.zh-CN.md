# 1.3.0 显示及帧诊断迁移边界

源自 S130 `58fbb28c3de8e10b79753f79461ecf30169f9f17` 的 `9a53ab9d`（成对 VSync 时间与序号）、`52904ee9`（GPU ring 自身前序退休），并核对 S130 最终 FrameTrace ABI 已为 2。原 TB322FC 路径仍由 `A830Fence::queuePass` 发布 version 1，第三字段是 IRQ/poll，不能将它重解释为新 ring。对原板级路径，IRQ 内先存 timestamp，再 release store 序号；读序号和 timestamp 在同一 IRQ lock 中取样。真实 FC staged flipper 通过 HostHw 确定性竞态注入验证，不用 donor 物理寄存器或面板参数替换 FC。

离线 `erhai-bench trace analyze` 支持 header v1/v2，拒绝 GPU/显示环版本不同或时基不同。v2 显示的 flags 区分 pointer-only、新帧和 flip。不同 ring 可拥有相同 fence；显示 v2 只传 fence，不传 ring，所以多个候选 ring 时增加 `gpu_ambiguous_fences`，不产出 GPU 渲染时间。只在同一 ring 的退休范围匹配且有已观察的前序，才能报告 tail/overlap；验证 ring wrap 时不输出 v2 GPU 归因。后到退休保留 late 计数，不能证明帧呈现前的 GPU 完成。v2 的 fence flags 要求 finished/covered/known 均为真，非 timeout 错误不能成为成功退休。实际本地 v1 producer 及其 IRQ/poll 统计保留；新 reader 不把 S130 导出当 FC 的实机证据。

`lab.py frame-profile` 同字节和同 JSON 数据两种设备标签对照均判 inconclusive（不同格式/缩进/键排序无法证明采样独立）；synthetic 对照仍允许，真实不同值对照仍可比较。v1 的 shown events 与 v2 的 new frame 不混配。没有在物理 FC/OnePlus 测任何性能。

## 可复现 Linux 主机测试

完整 git 历史、Python3、gcc/clang、固定的 S130 公开代码；需要新输出目录：
```sh
ASAN_OPTIONS=detect_leaks=0:halt_on_error=1 UBSAN_OPTIONS=halt_on_error=1 \
 python3 -B y700_turnipmetal/v130/display/run.py --system /path/to/S130 --out /tmp/fc-v130-display
```
R2011–2510：A 跨 ring/退休边界；B 同 ID 多 ring、世代与截断；C pointer/new-frame、时基、刷新率与起始零；D header/schema/timebase 正负对照；E 真实 analyzer JSON 经原正式 lab.py 比较命令、等值重排和不同值。每组 100。6 个额外 fence flags 对照不计入 500。每轮明确期望和观察值。设备标签都是合成负对照。默认执行 ASan/UBSan，不把关闭 LSan 报为泄漏检查通过。

DPU race 回归位于既有 `test_panel.cpp`，走实际 FC `panel.prepare` / `panel.test` 与原固定 Elden、v0.15 输入；原 raw OnePlus `dpu_flip_host.cpp` 的尺寸不等同 FC，因此不能作为 FC 回归结果。
