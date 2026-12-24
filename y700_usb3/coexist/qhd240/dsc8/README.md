# TB322FC 长边 DSC 8 bpp 共存原型

H v0.14.8 主线已接入本目录的驱动补丁。生产路径通过 [live.py](../../../../y700_dp/live.py) 绑定现有 MMIO 映射，并在外屏扫描锁下检查和保留 DCE2。两通道使用 [LiveDock](../../../../y700_dp/LiveDock.h)，[USB 主机](../../../../y700_dual/MixedHost.inc)按连接代次借用 PHY。[音频线程](../../../../y700_headset/DisplayAudio.inc)在切换时排空旧播放图。以下 `Dock` 和 `Power` 调用说明仅适用于联合模型。H 版已通过[桌面启动验证](../../../../README.md#h-版实机验证)，本方案的三项共存仍待实测。

## 运行与选档

在本目录执行 `bash test.sh`。[构建脚本](prepare.py)先调用[上一层隔离生成器](../../bridge.py)，只在新建的空临时目录应用[驱动改动](driver.patch)。[主机模型](model.py)只在测试阶段应用[模拟设备补丁](host.patch)。退出时清理临时目录。需要本仓库原有工具、macOS 内核 SDK 和原包音频图。不会查询或更改本机的显示设备。

1. 长边实际协商 D 或 F，mux 3。沿用原有组合 PHY 和 DP 授权。仅当显示资源所有者已连续保留并供电 DCE2 的两个编码器时，在隔离版 `Dock::open` 的 `Power.dce2Ticket` 中传入本次物理连接的 ticket，保留至 `close()` 成功。默认值 0、旧 ticket、C/E 均不开启这条路径。这个值只传递资源所有者的授权，不能代替预约硬件。主机测试模拟授权，主线在写入前再次核对各 CTL 的占用。
2. 首次 `display()` 仍选原 RGB 默认档。只在直接 SST 接收端提供精确 RGB 时序、CTA 48 kHz 16 位双声道 LPCM、DSC 1.2 解码、FEC、RGB 8 bpc、四切片、块预测、行缓存和吞吐能力，且实训 HBR3 ×2 后，才在原菜单末尾追加 240 Hz。保留全部原 ID，菜单已满则不追加。不推断 MST、分支转换器和仅声明透传的设备能力。
3. 从当前 `catalog()` 复制完整目标时序，调用 `display(timing)`。若有音频在播，沿用原流程先停止并排空，再重试同一时序。返回成功也应核对新菜单的 `activeId` 和完整时序，因为安全回退同样可能成功。切换后以新的视频代次重启音频。USB 仍由原仲裁器发放控制器，只有实际协商并返回 `Progress::gen2` 才算 Gen 2。把 USB 交给短边时长边不再持有数据控制器，长边画面和音频可继续。
4. 失败时先停 INTF0，恢复编码器、PPS、DTO 和 FEC，仍为同一连接才写回接收端。解除未确认就保留资源并等待重试。先尝试刚才的 RGB 时序，完整时序已失效时再尝试默认档。HPD 丢失不向新接收端发送旧连接的撤销写入。C/E 仍用四通道未压缩 RGB 路径。

## 固定参数与依据

| 部位 | 本次配置 |
| --- | --- |
| 显示时序 | 972.680 MHz，水平 2560 + 48 + 32 + 80，垂直 1440 + 3 + 5 + 42，正 H 负 V。宽总线 486.340 MHz |
| [编码与 PPS](Profile.h) | RGB 8 bpc，DSC 1.2 目标 8 bpp，4 × 640 像素，片高 16，chunk 640 B，RC 模型 8192，行缓存 9 位 |
| [外屏 DPU](Encoder.inc) | DMA0/1、LM4/5、PP4/5 接 DCE2 的编码器 4/5，每个两片，CTL1 的 DSC 掩码 0x30，子刷新 0x104，主刷新位 22。压缩时停用原 MERGE_3D_2 路径，INTF0 数据窗口 427 个总线周期 |
| [传输](Transport.h) | 0x120 FEC_READY 在训练前设置，核对 0x280 新的解码状态后设置 0x160。MSA 使用原像素时钟，MVID/NVID 为 0x99b5/0x8000。每行每通道含 EOC 共 1284 个符号，按 FEC 开销选择 TU 47、有效 29、延迟 23。DTO 1/3，计数寄存器 426 |
| 音频保护 | PPS 在内存中为 128 B。流 0 写入 22 个小端字，LINK +0x1a8 至 +0x1fc。此前单独写头和奇偶校验，+0x2f8 只触发 PPS 刷新。+0x200 起的音频配置、ACR 和 SDP 由原[音频模块](../../../dp_audio/Display.h)负责 |

[原包记录](../stock.json)和[提取脚本](../stock.py)固定了模块版本、DT 和 PPS 写入边界。另对照该模块的 `dp_catalog_ctrl_fec_config`、`dp_catalog_panel_dsc_cfg`、`dp_catalog_panel_dp_flush`、`sde_hw_dsc_config`、`sde_hw_intf_setup_timing_engine` 和 `ctl_hw_flush_cfg_tbl_v1`。DCE2 的 DT 地址相对 MDSS 为 0x83000，按[工程 MDP 基址](../../../../y700-macos/drivers/soc/display/Sm8750Dpu/DpuHw.h#L127)减 0x1000 后为 0x82000。选择这对编码器是原型方案，不能从 DT 推断它们在实机上空闲。

RC 和 PPS 参照 [Linux DSC helper](https://codebrowser.dev/linux/linux/drivers/gpu/drm/display/drm_dsc_helper.c.html#561)，接收能力和握手参照 [DRM DP 定义](https://codebrowser.dev/linux/linux/include/drm/display/drm_dp.h.html#244)，符号开销参照 [DRM 链路计算](https://codebrowser.dev/linux/linux/drivers/gpu/drm/display/drm_dp_helper.c.html#4680)，DTO 和打包参照 [Qualcomm DP panel](https://android.googlesource.com/kernel/msm-extra/display-drivers/+/ea5b69a0327130b9553a3ad6ede3efb2734be756/msm/dp/dp_panel.c#1399)。TU、数据窗口与路由为该时序计算的候选配置，仍需实机校验。

## 验证范围

- [联合测试](Exercise.inc)运行派生的 DP 桥、DPU 扫描输出、原双口仲裁、USB 会话和音频状态机。AUX、MMIO、帧推进、DSP 回包和 USB 速率均由主机模拟。EDID 与 DPCD 是构造数据。
- arm64e 四个对象以 `-Werror` 编译，主机测试启用 ASan 和 UBSan。D/F、两种方向、两种启动顺序、64 次 USB 交接、正常 IRQ、回到 2K120、C/E 四通道 240 Hz 通过。
- 14 项准入拒绝、32 项启动回退、停止时的 INTF0 / AUX / 寄存器失败重试、HPD 丢失、IRQ 丢失解码或 FEC、HBR3 训练失败降至 HBR2 通过。原 DP、USB、音频和双口回归另行通过。
- 未取得同一扩展坞和显示器的完整实测 EDID、DPCD。后续硬件验收需在同一会话确认使用两条 HBR3 通道、接收端实际解码 DSC、屏幕 240 Hz 无丢帧或欠载、PCM 连续且音画同步、USB 协商 10 Gbit/s 并在负载下稳定，最后验证双口往返和拔插。Gen 2 的信令速率不等于文件读写速度。
