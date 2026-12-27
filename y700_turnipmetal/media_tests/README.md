<!-- SPDX-License-Identifier: LicenseRef-MITNC-1.0 -->
# TM03 媒体回归

03 的解码会话已启用 Open-GOP 准入。这里复用 [tm03.stage](../tm03.py) 生成的解码器、原有 [HEVC 状态测试](../../y700-macos/drivers/soc/video/tests/hevc_random_access_host.cpp) 和实际的 `Session`、`admit()`。[TM03 视频补丁](../open_gop.patch)作用于独立暂存目录。保留 VPU 固件校验、编码前 GPU 等待和 UBWC 截图。

## 离线复验

按[公开主机测试](../../y700_ci/README.md)准备 Python 3.11+、Clang 和固定的 `../turnip-upstream-015`。在仓库根目录运行，需开启 Python 断言。使用 Python 虚拟环境安装 FFmpeg，也可通过 `IMAGEIO_FFMPEG_EXE` 提供有 libx264、libx265 Main10 的 FFmpeg 可执行文件绝对路径。

~~~sh
python3 -m pip install --only-binary=:all: --no-deps imageio-ffmpeg==0.6.0
python3 -Bu y700_ci/models.py tm03-media
python3 -B y700_turnipmetal/media_tests/test_stream.py
python3 -Bu y700_turnipmetal/media_tests/run.py
~~~

可加 `--samples ../tm03-media` 将本次验证的四份静音 MP4 留在仓库外的新目录。默认在临时目录生成并清理。脚本打印 FFmpeg 版本、可执行文件和每份视频的 SHA-256。不同构建的编码输出可能不同，逐帧对照均取同一次生成的样片。

- 每份视频含 24 帧自制测试图，8 fps。使用 FFmpeg 软件解码连续播放，再从 1、2、1 秒分别跳转，逐帧比对 SHA-256。854 × 480 的 AVC 8 位、HEVC 8 位应通过 03 格式准入。AVC High 10 是负例，03 需拒绝该配置。
- 854 × 480 HEVC 8 位和 3840 × 2160 HEVC Main10 均使用开放 GOP。由 FFmpeg 提供每个压缩包的时间戳与长度，按解码顺序送入 03 准入函数。连续播放时两个 CRA 后的 6 个 RASL 均保留。分别在第 8、16、8 帧重新打开会话时，每次都仅跳过初始 CRA 的 3 个 RASL，不分配输入。把 03 输出的 Annex B 数据交给 FFmpeg 解码，逐帧对照连续播放的对应区间。
- [解析异常回放](test_parser.inc) 在 AVC 8 位和两种 HEVC 流中注入截断、无图像、空 NAL、禁止位及未转义起始码。HEVC 还核对时间层、首片与 RASL 次序。拒绝后核对计数、锁、POC 和令牌，再投递同令牌的合法输入。三种格式共输出 14 路归一化码流，逐帧对照 224 张可见图像。
- 使用 ASan 和 UBSan。检查截断包、重复令牌、首次分配失败与重试、跳过帧的空图像和唯一回执。原有人工模型另测 BLA、RADL、POC 回绕、取消与会话重开。缺工具、样片不含预期跳转点、断言失败或解码异常都会导致流程失败。

### 分片启动和样本尺寸

`tm03-media` 在原有 VT 合约测试中运行 [test_start.inc](test_start.inc)。它调用解码器的 `start()`，截获四种 HEVC 像素格式的 TDsr 消息，检查画布和分片要求。消息占 1256 字节。1024 或 1255 字节的缓冲必须拒写完整消息，尾部哨兵不能改变。

AVC 和 HEVC 的宽度必须与 SPS 可见宽度相同。仅当没有顶部裁剪，且可见高度、编码高度按现有 VPU 规则向上对齐到同一值时，容器还可使用该对齐高度。1920 × 1080 可用 1088 行表示，输出仍为 1080 行。测试通过 `queue()` 拒绝 1072 行、受保护或截断的输入，再用同一会话接收合法帧。VP9 和 AV1 样本仍须与会话尺寸完全相同。

### 同一会话的跳转与坏帧

- 复用同一会话，交替跳到第 8、16 帧共 20 次。只认明确具名的 `ResetDecoderBeforeDecoding` 和有效的真布尔值。测试假值、重复键、损坏的属性表和其他附件。上游 26C91 的私有索引 10 在 26C62 尚未确认，保留为负例。
- 跳转点的 CRA 以 BLA_W_LP 送出，随后的 RASL 返回空图像。首次跳转的规范化输出另交 FFmpeg 解码并逐帧对照。测试读取真实的表面回收与分配分支，核对失败释放、空 RAW、重复使用、下一帧申请及关闭。
- 使用板端 HFI 状态机和模拟固件回放破损帧、溢出、致命错误及取消。确认合法空图像仍归还 RAW，后续帧使用同一会话，未知令牌和只读冲突仍失败。

## 实机验收边界

该测试用主机内存和锁替代内核，模拟回执，使用软件解码，不涉及 VPU、真实 DMA、应用播放时钟或屏幕输出。与 `lab.py --tm03 --host-only` 中的 GPU 等待、异常收尾、读回和翻帧模型共同使用。

目标机获准测试后，记录源码与 BOOT.BIN 摘要、样片摘要、播放器、实际解码路径、内外屏模式和电源状态。按连续播放、往返跳转、暂停恢复、快进、录屏停止、GPU 等待超时、截图时翻帧分别记录掉帧、错色、花屏、退出时间、未释放的引用和峰值内存。压缩和线性路径使用相同静帧核对颜色、方向与边界。检查切帧读回是否拒绝混合帧，确认忙状态解除后可再次截图。以上短片仅作兼容性检查，吞吐、功耗和长时间稳定性需另用真实负载验收。
