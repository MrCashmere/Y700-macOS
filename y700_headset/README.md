# Y700 第四代 USB-C 被动耳机与耳麦

离线开发版。目标是本机 TB322FC、E 基线和 917f843 板级配置。已验证主机模型、编译和独立内核集合链接。尚未在平板验证模拟输入输出、短边开关版本、耳放增益、声道极性、爆音、声音质量、睡眠恢复和双口并发。没有实现 MBHC 线控按键事件。USB DAC 与 DP 数字音频走其他路径。

## 交接接口与构建

1. 使用项目原有的 repro-v4/work 复现结果，包括 y700_av 生成的 MI2S 头文件、图和序列器。构建需 Mac、Xcode Command Line Tools、Python 3.11+ 及 repro-v4/bin。只在构建副本中操作。先应用 917f843 的内置麦克风补丁，再叠加本模块，单独跳过本模块仍保留 v5 双麦。
2. 在 latest 下执行 `bash y700_headset/build.sh "$native/ErhaiAdsp"`，把生成的 Y700Accessory.o 加入 ErhaiAdsp/objects.json，沿用已有模块加载次序。执行 `python3 -B y700_headset/overlay.py "$native"`，其中 native 是临时 native-kexts 目录。脚本在临时目录派生并编译 8 个对象，再替换 ErhaiAudio、ErhaiAudioOutput 的对应对象。IOKit 使用 macOS arm64e kernel ABI 和虚表填充。保留原有 HAL 客户端的授权检查。
3. 在可睡眠、串行的附件工作线程调用 `int y700_accessory_switch(unsigned port, unsigned mode)`。端口 1 为长边主开关 0x43，2 为短边副开关 0x42。模式 0 恢复 USB，1 请求模拟音频，2 和 3 分别请求主端正反向 DP AUX。成功返回 1，失败返回 0。非零模式间切换先回到 0。发生错误后先确认 0，避免沿用未确认的开关状态。相同模式重复通知不改路由。附件识别和 DP 协商由外层处理，仅有音频附件事件才能申请模式 1。DSP 驱动尚未注册时拒绝进入音频模式。GPIO29 数据归属仍由双口模块管理。
4. 端口工作线程仅对已持有的音频口调用 `int y700_accessory_poll(unsigned port, unsigned resume)`。正常每 1.5 秒调用并传入 0，检测到系统睡眠后首次传入 1。返回 1 继续持有，返回 0 由工作线程恢复 USB 再按实际 UCSI 状态重试。无转接头时无需轮询。
5. 运行 `bash y700_headset/test.sh`。加 `--link` 会在一次性目录把本模块与现有复现对象链接成内核集合，检查驱动和路由标记，随后清理。测试不读写连接的平板。

## R3.1 的 DIO4480 路径

R3 在长边 `0x43` 五次读到 `0xf1`，与 [DIO4480 Rev 1.2 第 13–24 页](https://www.dioo.com/admin/api/upload/img/1702018540920.pdf#page=13) 一致。短边 `0x42` 也独立读 ID。R3.1 按每口实际型号选择 DIO4480 或 onsemi FSA4480 流程，未知型号不写入。仅主口可申请 DP AUX，两个口均可申请模拟音频。

- 根据本机原厂驱动的音频初始化顺序，复位后配置缓升时间及麦克风阈值，设置 `12h=0x0d`，每 5 ms 检查一次，至多 10 次，等待自清为 `0x0c`。分段等待 60 ms 后读取插孔状态，并在 25 ms 后再次核对。与原厂长等待相比，这组缩短的等待时间仍需实测。
- `17h` 低四位的 1、2、4、8 分别对应空载、三段和两种麦克风极性。三段耳机额外重选地线，保留内置双麦。复核 `04h`、`06h`、`07h` 后再切换音频图。DIO4480 不读 FSA 专用的 `1Ah` 和 `1Bh`。拔掉转接头会停止检测并核对 USB 通路。
- 每个端口在附件失效时更新独立计数。快速拔插即使最终仍显示已接入，也会取消上一轮检测和音频图切换。检测等待和音频回调均释放 SE5。可在 `Y700 DIO4480` 日志核对端口、检测状态、插孔类型与引脚读数。
- 主机回归覆盖两个口的空转接头、三段、两种四段极性、错误回读、热拔插、唤醒、超时、逐次 I²C 失败、主口 DP 与短边模拟音频并用。录音来源、听感和外放恢复仍须在真机确认。

## 路由

- 主副口开关共用 SE5。先检查 GENI 忙状态和 TLMM 归属，每次 I²C 事务结束恢复 GPIO52/53。读取器件标识，核对 DP/USB 开关实际状态。进入模拟模式时触发自动插孔检测，核实三段或四段及 SBU 麦克风极性。首次有耳机时等待内置音频图退出后再切入。移除或重配正在使用的耳麦时先等旧图停止。无响应、识别不清或读回错误时尝试恢复 USB。共享总线的固件并发访问仍须实测，软件忙状态检查不能代替固件仲裁。
- 空转接头保留开关和端口，系统继续使用内置扬声器和双麦。FSA4480 在空转接头或耳麦流空闲时，按手册图 4 重新检测，同时检查寄存器 1Ah 和 1Bh 是否均达到 1Dh 的高阈值，避免开路时旧极性被当成已接入。稳定状态不重复发布 HAL 通知。睡醒后清除已上电、复位和偏置准备的缓存，按型号重新配置开关并在下一次录放时重新准备 WCD。读器件标识失败或音频忙超时时保留唤醒重试。
- 手册指出 12h 主动检测会短时断开音频。耳机录放中仅观察 17h，变化经二次确认后才停图重测。若芯片保持旧值，持续录放期间单独拔插转接头的 3.5 mm 一端可能推迟到音频空闲后识别。整只转接头的拔插走 UCSI。设备树启用了 USB-C MBHC，Linux WCD939x 驱动提供按下、释放中断与阈值设置，但本机线控阈值、键位和中断递交通路尚未确认。
- 耳机使用 CODEC_DMA RX0、LPASS RX0/1、SoundWire DP1/2/3、WCD939x 耳放。复用录音路径的 PRM 时钟与硬件工作队列，保持扬声器原有 MI2S 图。耳机打开时有额外 PCM 衰减和 20 ms 渐入。第一次通电请用测试负载和小音量检查，暂勿佩戴。
- 三段耳机保留内置 AMIC1 和 AMIC4。四段耳麦独占 ADC2，走 AMIC2、MICBIAS2、SWR_MIC5、DEC0、CODEC_DMA TX3 单声道。将单声道复制到现有双声道 HAL 环形缓冲，保持设备 UID 和控制接口。拔出恢复双麦。通过驱动属性 Y700AnalogPort、Y700AnalogJack、Y700HeadphonesActive 和 CaptureHardwarePhase 区分附件识别、图启动和硬件状态。属性本身不能证明物理录放成功。
- 验收使用已知无 DAC 的转接头，两个端口各测正反插、三段耳机、四段耳麦、两种极性、左右声道、静音、热拔插、启动时接入、全双工和休眠恢复。分别轻敲机身麦与耳麦核实输入来源。另测长边 DP 搭配短边耳麦、键鼠与充电同插，以及真实外放恢复。空转接头先接入，随后在不产生 UCSI 变化的情况下分别测试空闲与连续录放时插拔 3.5 mm 端。

## 参考

本机 DTBO 第 51 项的 fragment@81、84、50 和 Sun v2 基树，原厂 SKU2 音频 mixer、resource manager 及 ACDB 分析见工作区五项调研。开关寄存器参考 [onsemi FSA4480 Rev.4](https://www.onsemi.com/pdf/datasheet/fsa4480-d.pdf)。SoC 参考锁定的 [Linux SM8750](https://github.com/yzddmr6/linux-sm8750/tree/658c139dd9f3f51acd019545febb65f7a7956be2) 的 sound/soc/codecs/wcd939x.c、wcd-clsh-v2.c、lpass-rx-macro.c、drivers/soundwire/qcom.c 和 sm8750.dtsi。WCD 时序与寄存器适配采用 GPL-2.0-only。原 Linux 贡献者包括 The Linux Foundation、Qualcomm Innovation Center 与 Linaro。继承的其他代码沿用各自文件的 SPDX 许可。
