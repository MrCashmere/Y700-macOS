# FC 1.3.0：视频空帧与通知改良

范围：联想 FC 自己的 VPU/HFI 生命周期及 VideoToolbox 消息队列候选源码。上游配对系统固定 `58fbb28c3de8e10b79753f79461ecf30169f9f17`。不调整硬件地址、板级校准、认证、签名、内存预算或目标安装包。本阶段不会验证真实视频解码、显示或 macOS 内核链接。

|来源|FC 原状|1.3.0 适配|
|---|---|---|
|a71b10f5|已拥有 FC token/RAW credit、corrupt/overflow 空图恢复；正常零字节 AVC RAW 被回收到固件，等待 token 不能完成|仅合法 **Submitted** token 的 AVC/HEVC 空帧变为无有效像素的正常完成；VP9/AV1 只在明确 NOSHOW 时完成。陌生、已退役、尚未提交、已经持有 picture 的 token 不会获得二次完成。保留 cleanup、LAST、readonly、RAW owner/credit、fatal error 检查。|
|17added6|普通 IRQ handler 清除后仅当旧 status 有 pending 才唤醒。status read 与 clear 之间的消息可能丢失 IRQ|无论旧 status 是否有消息，在实际清除和 barrier 后唤醒 reader。pending 位依然决定 handled/spurious；watchdog/storm、mask、quiesce 不变。|
|d9c11147|VT selector4 空操作，队列非空时 framework 读到不能处理的消息后未必收到下一条通知。queue mapping 失败后旧代码留下未映射 queue 实例|在原 sendLock 下根据当前未读 head 再通知一次；新消息**成功**进入队列时重新允许通知，失败入队不反复触发。映射成功才发布 queue，失败释放候选。保留原客户端 task/UUID 校验、快照长度、IOSurface ID 校验、capture及drop计数。实际 IOKit 调用仍需 Apple SDK 目标链接验证。|

## 离线复现

已有干净的上游 S130 checkout 时：

```sh
python3 -B y700_turnipmetal/v130/peripherals/run.py --system /path/to/S130 --out /tmp/fc-video130-new
```

运行使用 v120 FC candidate 的原始 decoder、GOP/portrait 适配和实际 `tests/stream_host.cpp` 中的 HFI peer；生产 IRQ helper 和 VT retry helper 直接包含进测试二进制。新增 R2511–2710：200 个 AVC HFI 空 RAW 组合，4种并行深度×5个RAW槽×5种 token 类×2种 picture metadata。R2711–2810：100 个 IRQ 场景，状态快照、突发消息大小、5种到达窗口、reader 单条/批量。R2811–3010：200 个 VT 通知场景，用队列深度、消费者预算、操作顺序、成功/失败入队改变队列头及重复通知策略。额外 CODEC 日志检查四种 codec 的空帧分支及 NOSHOW，不是真实多格式解码证据，也不计入上述500轮。使用 GCC + ASan/UBSan；本次 cloud 环境以外部 `ASAN_OPTIONS=detect_leaks=0` 运行，不能宣称已泄漏检测通过。脚本保留 CI 提供的 sanitizer 环境（附加 halt_on_error=1），不强制关闭 LSan。

旧版失败的真实证据在 `evidence/baseline-first-failure.txt`。需对照同一测试：原 FC R2511 应完成1、重排0；实际完成0、重排1，旧版本测试退出1。复现旧版将 `v120/stage.py` 的 `video(out)` 导出作为源码，沿用 run.py 中的 C++ include 路径与 host CommonCrypto 兼容头，将 `stream-rounds.cpp` 编译/运行即可。

## 其他上游外设项的适配边界（未进入本候选）

- 78a3218a SerDes DMA：FC 已有独立 `y700_touch_dma` transport/lifecycle 及 board pin 验证；Erhai SPI DMA 实现不能直接覆盖 FC 的资源归属/物理地址。
- 501d0cd0：上游 `PenEvents.h::tabletTilt` 为 NXTabletPointData int16 输出；FC `StylusHid.h` 的 HID descriptor 仍是 -60..60 度/8bit，旋转由 FC 自身坐标变换，直接复制 NX 缩放会破坏 ABI。
- 5b9d61b3/fbedbcb1：上游把长消隐 1360.8MHz 的 4K120 换成 CTA-861 1188MHz / 4 slices，并允许 DSC 原生分辨率≤60Hz 默认。FC `y700_dp/Y700Dp.h::scanout()` 对 UHD/RGB565 现有 594MHz/60Hz 上限；`select()` 初连优先 CTA VIC16 1080p60（恢复路径）。v120 `hidpi/Preferred.h` 已独立使用 EDID 声明原生 preference，但并非强制切模式。直接移植上述默认选择或 4K120 将破坏 FC 既定合同；未获得 FC 链路/DMA/DSC 回执前不扩大 mode 宣告。
- a5dd4c14/2904cfec：Erhai OSK 的 AX point-focus/trackpad 模式不同于 FC `Y700Keyboard/Keyboard.m`；本阶段保留既有窗口几何，不引入额外焦点/辅助权限、键鼠注入或全局手势。
