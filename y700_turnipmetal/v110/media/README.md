<!-- SPDX-License-Identifier: LicenseRef-MITNC-1.1 -->
# FC / TM110：输入数字增益与 HAL 音量刻度的一致性

来源：[OnePlus 1.1.0 @ 7e6ee04](https://github.com/yzddmr6/onepluspad-2pro-macos/commit/7e6ee045c7da64aacc8f24fb7ec8e6a7ea2e34e0) 中 [8a93513](https://github.com/yzddmr6/onepluspad-2pro-macos/commit/8a93513af622676bb0d4acb321c6c01a80dab7a6)，作者 percyHu1997。复用原 FC 音频文件原许可证（BSD-2-Clause-Patent）及既有归属。此处改动和测试是分支源码阶段的增量，不是另一台设备的音频硬件实现。

## 不一致与实际适配

* FC `Sm8750Audio/AudioLevelDictionary.h` 已向 Core Audio 描述原始 0..100 的 -36..0 dB 映射；`Sm8750Audio/AudioCapture.h` 已具备对应 Q15 表，Raw 0 特例为数字静音。原 FC `CapturePipeline.cpp::popLocked` 却使用 `sample*level/100`，使 Raw 50 的 PCM 幅度约为 1/2（-6.02 dB），而已发布的控制值应为约 0.126（-18.00 dB，Q15 值 4125）。
* 本适配从原仓库 v100 的 `audio_candidate.stage` 生成既有 FC 音频源，严格匹配四个实际依赖文件的 SHA-256，复用 1.0.1 已适配的有符号 Q15 最近舍入（`OutputVolume.h`）。每个已读取的缓冲区只查一次现有表，将其用于真实 `popLocked` 样本处理；不变更通道、复制、FIFO、启动/停止、音量饱和、静音或采集请求控制。
* 仅输出 C++ 源码阶段的完整 FC 音频目录，不生成链接目标、系统包或安装包。未引入上游麦克风 tap、AOP/HAL 插件、持续监听或音频权限变化。

## 离线回放

在完整仓库、已固定的公开 1.1.0 源树上运行，指定新的仓库外输出目录；无需设备或音频输入：

```sh
python3 -B y700_turnipmetal/v110/media/run.py \
  --system /path/to/oneplus-1.1.0 --out /tmp/fc-audio-gain-new
```

`audio/y700-macos/drivers/soc/audio/CapturePipeline.cpp` 为实际生成候选源码；`verification.json` 仅在各门槛全部达到后写入。主机夹具直接抽取新、旧候选里的 `requestLocked`、`popLocked`、`controlLocked` 函数及相关字段声明，不模拟新 gain 算法；以独立数学 dB→Q15 幅度及 64 位带符号舍入为 oracle。使用人工生成 PCM16 全码字，不接触私人音频，也不调用任何设备 API。

| 判定 | 旧源 | 新源 |
| --- | ---: | ---: |
| 101 个增益级 × 65,536 个 PCM16 值 | 6,619,136 样本 | 同一组样本 |
| 同一完整判定集（含 FIFO、满空、控制级、静音、尾部、wrap 与控制边界） | 6,619,854 | 6,619,854 |
| PCM 样本与独立 oracle 失配 | 6,486,227 | 0 |
| 四个输入源故意漂移 | 全部拒绝 | 4/4 |
| 既有生成 FC 扬声器增益、source-buffer 回归 | 保留 | 2/2，扬声器 6,750,555 判断 |

本次实际运行环境 x86_64 Linux（G++ 14.2.0），ASan + UBSan，LeakSanitizer 因ptrace限制关闭，不能宣称泄漏验证。输入 `CapturePipeline.cpp` SHA-256 为 `594860b055e66334561770a3f5c235900bc8c6087867d3b459a7dcbde9ec6209`；输出为 `6841d47a7698b1cf7ce146161acf25ebd382331fb5185cae53717192394def67`。每个其他表/扩展来源的 SHA-256 入报告。

**未验证**：设备采集信号幅度、真实声卡及 DSP；实际录音、灵敏度、噪底、声学增益、麦克风 tap、Siri；Apple CF/HAL 实际交互、完整 FC 驱动链接或目标运行。不能从离线 PCM 数学一致性推出硬件或完整 1.1.0 已交付。
