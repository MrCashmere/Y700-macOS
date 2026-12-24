# TB322FC 长边 2560×1440 240 Hz、DP 音频和 USB 3.2 Gen 2 共存评估

后续的 [DSC 8 bpp 隔离原型](dsc8/README.md)已完成 arm64e 对象编译和主机联合测试。下文记录实现前的基线与可行性评估。H 版已接入该方案并通过[桌面启动验证](../../../README.md#h-版实机验证)。两通道 DSC、DP 音频与 USB 3.2 Gen 2 共存仍待实测。

**有条件可行，G 基线尚不能实现。** 建议先验证长边 D/F、HBR3 两通道、SST、RGB 8 bpc、DSC 1.2 压到 8 bpp、FEC 和 48 kHz 16 位双声道 PCM。D/F 给 USB 3 保留独立的高速线对，10 Gbit/s 不从 DP 预算里扣。保留 C/E 四通道直连的原有 2K240 路径，此时同口数据限于 USB 2。依据为[本项目的引脚表](../../../y700-macos/drivers/soc/dp/DpPort.h#L83)及 [VESA 的两通道并行说明](https://www.vesa.org/wp-content/uploads/2017/06/VESA-DP-Tech-Update-62117.pdf#page=27)。

本页的 `check.sh` 只做主机研究，不放行模式、不接管控制器、不操作设备、不集成或打包。现有[共存模块](../README.md)和双口切换保持原样。

## 带宽判定

采用[同屏时序样例](../../../y700_dp/ModeBudgetTest.h#L24)，总像素 2720×1490，像素时钟 972.68 MHz。[HBR3 每通道 8.1 Gbit/s](https://vesa.org/displayport-developer/why-displayport/)，扣除 8b/10b 后两通道为 12.96 Gbit/s，四通道为 25.92 Gbit/s。未压缩 RGB8 需要 972.68 MHz × 24 = 23.34432 Gbit/s。即使完全忽略消隐，2560 × 1440 × 240 × 24 仍需 21.234 Gbit/s，缩短消隐无法补足差额。双像素扫描降低内部时钟，不会减半线缆流量。

| HBR3 两通道下的传输格式 | 视频原始需求 Gbit/s | 加入模型余量和 PCM 后 Gbit/s | 每 64 符号折算需求 | 结论 |
| --- | ---: | ---: | ---: | --- |
| RGB 8 bpc | 23.34432 | 23.485922 | 116 | 超出 |
| YCbCr 4:2:2 8 bpc | 15.56288 | 15.657794 | 78 | 超出 |
| YCbCr 4:2:0 8 bpc | 11.67216 | 11.743729 | 58 | 带宽足够，当前输出和接收端对此档均未确认，细小彩色文字会损失色度细节 |
| RGB8 + DSC 12 bpp | 11.67216 | 12.049095 | 60 | 余量较小 |
| RGB8 + DSC 10 bpp | 9.72680 | 10.045343 | 50 | 备选 |
| **RGB8 + DSC 8 bpp** | **7.78144** | **8.041591** | **40** | **首选，约余 4.92 Gbit/s** |

[离线模型](check.cpp)用每行 4 个 640 像素切片，按每片每通道向上取整，SST 每片另计一个结束周期。参考 [Linux 的链路开销算法](https://codebrowser.dev/linux/linux/drivers/gpu/drm/display/drm_dp_helper.c.html#4680)，假设时钟余量 0.6%，压缩时另加 FEC 2.4016%，最后加 PCM 净荷 0.001536 Gbit/s。沿用[当前工程的 62/64 筛选线](../../../y700-macos/drivers/soc/dp/DpEdid.h#L60)保守比较。折算值不能直接写入 TU 寄存器。HBR2 两通道的 DSC 8 bpp 在这个模型中为 60/64，也只通过预算初筛。

本估算没有验证真实 TU 延迟、压缩时钟 DTO、行尾填充、音频时钟恢复，以及 PPS、时间戳和音频数据包在消隐区的排程。240 Hz 指扫描信号，应用帧率和 USB 实际吞吐需分开测量。

## 原包与现有源码

[原包提取结果](stock.json)可用 [stock.py](stock.py) 重现。脚本核验本地 `vendor_boot.img`、`dtbo.img` 和原厂 `msm_drm.ko` 的哈希，临时解包，不加载驱动。

- 51 号 SKU2 覆盖层和基础树 2–9 共八组结果一致。DPTX0 的 `qcom,dp_display@af54000` 开启 DSC、FEC、连续 PPS、宽总线和 4ppc。Alt Mode 端口为 0，DWC3 最高声明 `super-speed-plus`，两者指向同一个 `0x088e8000` 组合 PHY。硬件声明无法证明扩展坞实际协商了 D/F 或 Gen 2。
- MDP 报告 DSC 1.2、行宽字段 2560、四组共八个编码器条目，和 [SM8750 DPU 12.0 目录](https://codebrowser.dev/linux/linux/drivers/gpu/drm/msm/disp/dpu1/catalog/dpu_12_0_sm8750.h.html#315)相符。内屏也使用 DSC，当前没有实机的空闲编码器及可路由关系快照。必须核实内屏所占 CTL、PINGPONG、DSC 配对和外屏 CTL1→INTF0 的连接。不能按编号认定某组空闲。
- 原包 `qcom,max-pclk-frequency-khz` 为 675000。工程现有[双像素扫描](../../../y700_dp/SplitPlan.h)对该时序使用 486.34 MHz，原始流仍是 972.68 MHz。原厂压缩模式的时钟限制、分频和吞吐要另验。现有[四通道实机记录](../../../y700_dp/README.md)不能替代两通道压缩测试。
- 原厂模块包含 `dp_ctrl_fec_setup`、`dp_catalog_panel_dsc_cfg`、`dp_panel_update_pps`、`dp_catalog_panel_pps_flush` 等函数。项目现有[出图逻辑](../../../y700_dp/upstream-533.patch#L3106)将 P0 压缩 DTO 置零，[模式表](../../../y700-macos/drivers/soc/dp/DpExternalModes.h#L38)只接受 RGB8，[外屏资源保护](../../../y700_dp/output_patch.py#L108)会拒绝已占用的 DSC。两通道模式表继续拒绝未压缩 2K240。不能仅放宽模式筛选或复用内屏 PPS。

### PPS 与音频的寄存器边界

对本次原包的单流 0，[提取脚本](stock.py)核对了 `dp_panel_hw_cfg` 的 128 字节 PPS 生成缓冲区、实际写入长度 88 字节，以及 `dp_catalog_panel_dsc_cfg` 按 22 个 32 位字循环写入的偏移。LINK 相对偏移从 `0x1a8` 到最后一个字 `0x1fc`。这只描述这份驱动的寄存器窗口，不改变协议中的 PPS 长度。

[音频模块](../../dp_audio/Display.h#L66)的配置寄存器是 `0x200`，ACR 是 `0x210`，SDP 控制是 `0x228/0x22c`。若把 128 字节直接连续复制到 `0x1a8`，写入会延伸至 `0x227`，覆盖音频控制与 ACR。内存测试复用了真实音频启动及恢复代码，在这 22 个字中放入标记，验证音频启停保留标记、模拟刷新保留音频区。没有生成或发送真实 PPS。

## 还缺的实机证据

1. **扩展坞与屏幕**。目标链路须实际协商 D/F，并同时提供 10 Gbit/s USB 数据。优先选择支持 SST、DSC 和 FEC 的链路。透明转发时最终显示器要解码，扩展坞自行解码时要验证其后级仍能输出 2K240 和音频。显示器直连能出 240 Hz、扩展坞标注 DP 1.4 或 4K60，均不足以确认上述组合。
2. **接收能力**。本工作区找到了四通道直连日志和同屏时序，没有找到这条扩展坞链路的完整 DPCD 和 EDID。应核对 [DPCD](https://codebrowser.dev/linux/linux/include/drm/display/drm_dp.h.html#244) 的 `0x000–00f`、`0x060–06f`、`0x090`，有扩展声明时加 `0x2200–220f`。分支还需 `0x0a0–0a2`、下游能力和转换器限制。EDID 需保留 2K240 RGB 时序及 CTA 双声道 LPCM 能力。
3. **切片与编码**。按 [Qualcomm 参考驱动的像素率分档](https://android.googlesource.com/kernel/msm-extra/display-drivers/+/ea5b69a0327130b9553a3ad6ede3efb2734be756/msm/dp/dp_panel.c#1635)优先测试四切片，每片约 243.17 MPixel/s。切片数量和物理编码器数量须分别验证。后续才涉及 RC 参数、PPS、FEC 握手、链路压缩使能、TU/DTO 和音频 SDP 排程。
4. **双口边界**。数据切到短边时，长边可保留 DP 与音频，长边 Gen 2 需归还控制器。必须沿用原双口选择、停机及新代次授权，不跨口借通道。若压缩失败，保持 D/F 并回到当前链路与 EDID 均支持的模式，如样例 1440p120 或 1080p60。切到四通道需要新的协商，不应由显示驱动擅自抢占 USB 通道。

## 离线复现

从本目录执行。需要项目工具链、Apple clang、dtc、fdtget、fdtoverlay、lz4、tar 和本地原包。

```sh
bash check.sh
export PATH="$PWD/../../../../bin:$PATH"
python3 -B stock.py | diff -u stock.json -
```

有同一次连接的原始二进制记录时，可执行 `bash check.sh dpcd.bin edid.bin`。DPCD 文件从地址 0 开始，至少包含至 `0x90`，有扩展声明时须包含至 `0x220f` 并保留原偏移。EDID 为完整 128 字节块，当前上限四块。返回 0 仅表示通过目标配置的初筛，1 表示条件不足或需单独核对，2 表示输入错误。初筛保守要求明确报告 DSC 1.2、RGB8、四切片、块预测、足够的行缓冲及峰值吞吐，分支或只支持透传的设备留待人工确认。工具不访问平板、扩展坞或本机显示器。

本轮 ASan/UBSan 检查覆盖模拟 EDID、DPCD、扩展能力、截断、错误校验、模式表和音频寄存器。原共存测试的 64 次数据归还与重接、原双口 55,573 项和 Mac 与扩展坞 225,177 项回归均通过。它们验证现有路径，未执行真实 DSC 输出。
