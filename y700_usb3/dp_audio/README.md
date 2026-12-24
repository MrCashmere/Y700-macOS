# Y700 第四代 DP 数字音频独立模块

适用 TB322FC。H 主线使用 [Display.h](Display.h) 和 [Graph.cpp](Graph.cpp)，复用现有的 [ErhaiAudio 播放线程](../../y700_headset/DisplayAudio.inc)。当前完成编译和离线回放，尚未验证实机出声。

同一隔离目录的 [共存模块](../coexist/README.md) 复用本接口，在临时 DP 桥上验证视频、音频、USB 换路及清理顺序。

## 支持范围

长边接口、DPTX0、单流 SST、48 kHz 16 位双声道 LPCM。只使用已训练并正在显示画面的链路。音频能力来自同一次连接的完整 EDID。支持 CTA Basic Audio 或明确声明双声道以上 LPCM、48 kHz 和 16 位的同一条音频描述符。没有音频能力、EDID 损坏、视频未就绪、MST 或授权冲突时拒绝开启。通过 DP 转 HDMI 的设备仍需桥接器实际支持音频转发。

- [stock_dp.py](stock_dp.py) 校验与项目内置音频一致的 SKU2 原包 ACDB，提取 11 处相同的设备图。子图为 `0xb0000093`，容器为 `0xe00000c2`。核对四个模块、三条内部连接和 DP 输出实例 `0x434d`。将五个参数块转换为 472 字节负载，连同 APM、GPR 头共 512 字节。原包数据只在临时目录派生。
- [Graph.cpp](Graph.cpp) 把项目播放流接到设备图输入 `0x434a`，配置媒体格式、帧长因子、立体声通道分配、MST 索引 0 和发射器 0。设备图来自原包，运行时参数参考 Linux 的 [AudioReach 模块定义](https://codebrowser.dev/linux/linux/sound/soc/qcom/qdsp6/audioreach.h.html)和 [DP 媒体格式设置](https://codebrowser.dev/linux/linux/sound/soc/qcom/qdsp6/audioreach.c.html#607)。
- [Display.h](Display.h) 使用实际训练速率和通道数，配置音频采样包、时间戳、InfoFrame、复制管理、ISRC 和 ACR。除音频寄存器外，仅按掩码修改共享的 SDP 开关、包头来源和主链路电平低 5 位，保留视频水位及其他包位。退出时先关闭发包再逆序恢复。未写 AUX、QMP、视频时序、主链路使能、DPU、端口开关和时钟控制器。寄存器、包头和时钟参数参考 Linux 的 [MSM DP 音频](https://codebrowser.dev/linux/linux/drivers/gpu/drm/msm/dp/dp_audio.c.html)、[寄存器布局](https://codebrowser.dev/linux/linux/drivers/gpu/drm/msm/dp/dp_reg.h.html)和 [SDP 校验位](https://github.com/torvalds/linux/blob/v6.18/drivers/gpu/drm/msm/dp/dp_utils.c)。
- [DpAudio.h](DpAudio.h) 使用原项目的 `Sm8750OutputSink`、`ArSeq`、`ArPump` 和音量曲线。每期 480 帧，共 16 槽，最多 4 期在途。收到四次有效回执后通知播放就绪。静音和欠载补零。只使用 [Hardware.h](../../y700-macos/drivers/soc/audio/Hardware.h#L37) 定义的播放窗口，IOVA 为 `0x40000000`，映射 32 KiB，避开录音半区。未申请扬声器时钟或启动模拟功放。

## 独立验证

在本目录运行，依赖本机已有的 `repro-v4/stock.acdb`、`repro-v4/work` 中的音频源码与对象、项目 LLVM 工具及 Apple clang。下面的命令不需要连接平板。

```sh
../../../bin/python3 -B stock_dp.py
bash test.sh
```

[test.sh](test.sh) 在临时目录生成设备图并编译 arm64e 对象，检查认证间接调用和 21 个现有音频符号，再用实际 GPR 编解码、AudioReach 和播放队列运行 ASan、UBSan 测试。模型核对 EDID、RBR 至 HBR3、1/2/4 通道、包头、寄存器掩码、静音、欠载、DMA 循环、陈旧回执和八次重连。分别在 15 个寄存器写入点丢弃写入及撤销连接，在 12 个 DSP 步骤注入拒绝和拔线，另测时钟丢失、停机失败与超时。模拟回执不证明真实 DSP 已接受设备图。

其他模块的回归可以分别运行 `bash ../test.sh`、`bash ../check_arm.sh`、`bash ../check_isolation.sh` 和 `bash ../../y700_headset/test.sh`。

## 接口与归还条件

入口为 [Output.h](Output.h) 的 `y700dpa::Output<Hal>`。完整实例与平台接口见 [arm.cpp](arm.cpp)，调用和故障回放见 [test.cpp](test.cpp)。目前没有注册系统音频设备，没有连接真实 MMIO、DMA 缓存维护、GPR 消息循环或热插拔回调。

1. 同一物理输出长期保留一个实例。在串行工作线程内，由显示和音频所有者提供同一代的已训练链路、原始 EDID、显示与 DSP 代次、已映射的 `pcmAt(0)`、独占播放权和防睡眠保护。原播放流必须先完成归还，不能让扬声器或耳机与 DP 复用同一播放子图。仅在用户选择该输出后调用 `start`。每次重训、换模式或重新插入都应换代。
2. `current` 核对授权和双端代次，`linkClocked` 在每次 DP 寄存器访问前核对原链路映射、时钟和清理权。`rd`、`wr` 提供有序 32 位访问，`clean` 对指定 DMA 段执行缓存维护。不能用恒真值代替这些检查。
3. 在工作线程调用 `next(packet, monotonicMs, hostTicks)`，发送返回的非零字节数，随后继续调用至返回零。收到回复后调用 `receive`，发送失败调用 `sendFailed`。定时继续驱动 `next`，以处理 500 ms 数据超时、5 秒命令超时和清理重试。`volume` 更新音量及静音。
4. 停播调用 `stop`。拔线、换口、切换显示模式或睡眠前可异步调用 `withdraw`。继续驱动清理至 `idle`，再由所有者释放原时钟、映射和播放权。不得在新一代链路上回写旧寄存器。若处于 `blocked`，保留未归还资源。映射结果不明或 DSP 停机未确认时禁止复用 DMA。仅在平台已证实原 DSP 实例消失且映射失效后才允许 `recovered`。本模块不会重启 DSP。

后续获准接入测试环境时，仍需验证系统音频输出选择、真实 DSP 回执、直连 DP 和 HDMI 扩展坞左右声道、音画同步、静音、持续播放和待机恢复，并复查画面、双口切换、耳机与扬声器回切。
