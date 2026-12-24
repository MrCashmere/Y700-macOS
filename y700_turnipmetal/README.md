# TB322FC 的 TurnipMetal 合并实验

基线为 [Y700 I v0.14.9](https://github.com/MrCashmere/Y700-macOS/commit/5ec89c0fac51f32ab9265ff08a7682025e01b318)，图形栈固定到[一加 v0.15.0 预览版](https://github.com/yzddmr6/onepluspad-2pro-macos/releases/tag/v0.15.0) 的 [c5dee36](https://github.com/yzddmr6/onepluspad-2pro-macos/tree/c5dee36fa8637bc6b558168fc0609f5ae8750547)。

**仅供离线测试。** 实验版已接入内屏原生分辨率与 DP 双缓冲模式的 UBWC 扫描，尚未在 TB322FC 实机确认亮屏。脚本丢弃实验内核与临时文件树，不生成 BOOT.BIN、不连接设备。主线打包仍要求原来的 NativeAdrenoMetal。

## 已合并的部分

- [lab.py](lab.py) 先核对发布清单和两个压缩包的哈希。在 I 版项目文件树副本内，整包替换旧插件及其 Vulkan 库，保留新插件配套的编译器、缓存标识和签名。更新 Y700 原有路径下的探针，确认固件加载器相同。逐文件比较，限制变更范围。实际装入系统前还需要处理项目镜像、签名清单及回读验收。
- 先复现 E 和 I 内核，再把 I 的完整 GPU 模块替换为上游 50 个已构建的对象和描述文件。旧 GPU 的稀疏空闲调度未移植到新版。保留联想板级电源、DPU、面板、DP 输出、USB、音频等实现。重新链接并回读 AGXAccelerator 的插件名、主类和 IOSurface 依赖。
- [display.py](display.py) 在临时目录重建内屏及外屏显示驱动。内屏通过源码调用原有 60、90、120、165 Hz 切换和光标统计，编译时校验 I 版的字段布局。两个显示实例都在复制线程用 [GpuFrame](https://github.com/yzddmr6/onepluspad-2pro-macos/blob/c5dee36fa8637bc6b558168fc0609f5ae8750547/drivers/soc/gpu/GpuFrame.h) 等待当前底图及叠加层，超时、无服务或压缩布局不支持时跳过帧。回退到上一帧时再次检查该帧。
- [Frame.h](Frame.h) 与上游 Metal 端共用 [SurfacePixels.h](https://github.com/yzddmr6/onepluspad-2pro-macos/blob/c5dee36fa8637bc6b558168fc0609f5ae8750547/drivers/common/include/SurfacePixels.h)。同一像素格式可能有两种布局。以 1904 × 3040、单平面 AGX、偏移 0 为例，紧凑线性像素占 23,152,640 字节。当分配量达到 23,445,504 字节，生产者可能改用 UBWC。这是构造样本，还没有本机 WindowServer 的分配记录。

## 内屏

[panel.py](panel.py) 从 I 版重编 DpuFlip，将上游 [DpuUbwc.h](https://github.com/yzddmr6/onepluspad-2pro-macos/blob/c5dee36fa8637bc6b558168fc0609f5ae8750547/drivers/soc/display/Sm8750Dpu/DpuUbwc.h) 的配置与 Y700 双路扫描结合。要求 CTL0、VIG0 和 VIG1 各在正确位置，两路各 952 × 3040，源横坐标分别为 0 和 952。两路共用标志区及像素区起点，行距分别为 128 和 7680 字节，标志区共 98,304 字节。保留原有 DMA4 光标、刷新率、SMMU 生命周期和空闲统计。

只接受 GPU 已完成、无缩放或裁切的单平面 AGX `&BGA`，沿用 `yf` 和 `yl` 开关。V5 请求使用私有格式标识，旧消费者会拒绝。解码出错后，在下次请求或巡检时回到启动帧并停用压缩翻转，线性路径仍可用。压缩画面不交给 CPU 行读取和线性截图。用 [test_panel.cpp](test_panel.cpp) 驱动重编后的翻转引擎，检查寄存器、映射边界、拒绝路径、延迟生效和解码故障。

## DP 外屏

| 输入 | 实验路径 | 主机验证范围 |
| --- | --- | --- |
| 1904 × 3040 内屏 UBWC | VIG0、VIG1 共用 IOSurface 映射，DMA4 光标 | 双路地址、横跨分界线的光标、故障回退 |
| 双缓冲 DP，最大 1920 × 1080，UBWC | DMA0 读取压缩副本，DMA1 显示光标 | 1280 × 720、1920 × 1080 |
| DP 2560 × 1440，UBWC | 单路 DMA0 或双路 DMA0/1，线性 BGRA 回退 | 单路、双路、240 Hz DSC 链路配置 |
| DP 3840 × 2160，UBWC | 双路 DMA0/1，线性 RGB565 回退 | 分屏地址和步幅、DMA2 光标、右路解码故障 |

[external.py](external.py) 仅修改临时目录内的外屏驱动。[ExtPresent.inc](ExtPresent.inc) 在 GPU 完成后检查映射范围，向 DP 服务同步借出像素和可见光标的数据。[Dma.inc](Dma.inc) 在锁内核对代次、时序、槽位、管线占用及共享 MDSS 配置。底图按原始字节复制一次，包括标志区和补齐的图块。光标单独裁切到槽尾，最大 512 × 512。管线和寄存器位置对照 [Linux SM8750 DPU 目录](https://github.com/torvalds/linux/blob/master/drivers/gpu/drm/msm/disp/dpu1/catalog/dpu_12_0_sm8750.h#L83-L96)及 [SSPP 定义](https://github.com/torvalds/linux/blob/master/drivers/gpu/drm/msm/disp/dpu1/dpu_hw_sspp.c)。DP 只读共享配置，内屏尚未设置且现有配置不匹配时拒绝压缩翻转。UBWC 是帧缓冲压缩，DP 链路的 DSC 保持原有逻辑。

1080p 压缩帧需 8,392,704 字节，比紧凑 BGRA 多 98,304 字节。仅实验编译启用 `Y700_TURNIP_DP`，将 [DpExt.h](../y700_dp/DpExt.h) 的两个槽位起点调整为 `0xfe0f8000` 和 `0xfe9fc000`，每槽 `0x904000` 字节。槽位都在内屏末尾 `0xfde14800` 与保留区末尾 `0xff300000` 之间。普通 I 版仍使用 `0xfe328000` 和 `0xfeb14000`。**实机前仍须核对新增区域的 DPU SMMU 恒等映射及固件占用。**

CTL1 翻转超时后，禁止写入两个槽位，直到确认延迟生效或旧输出停稳。DMA0 报解码错误时，下次提交恢复线性配置。若输入仍压缩，先切到清零的线性帧，重新设定模式前拒绝继续解压。停稳后清理旧压缩数据。[test_external.cpp](test_external.cpp) 同时运行复制线程的提交方法与 DP 输出代码，模拟 IOSurface、时钟、内存和寄存器，覆盖缓冲区边界、过期提交、光标冲突、延迟生效、停机失败、拔线和回退。

### 2K 和 4K 的内存与映射

这里的 2K 取项目现有的 QHD 2560 × 1440，4K 取 UHD 3840 × 2160。两种模式只接收与当前输出等大的单平面压缩底图。上表的测试均为主机模拟。核对了板级内存布局、生成的 DPU 页表和模拟寄存器，尚无实机 SMMU 寄存器转储或实际显存峰值。

根据 [布局函数](Layout.h) 及上游 `SurfacePixels.h`，4 字节像素的行距向上对齐到 256 字节，图块高度向上对齐到 16 行。压缩标志和图块均整页分配。预留量按完整容量计算，画面压缩率不会减少所需的地址空间。

| 模式 | 像素行距 | 标志行距 | 标志区 | 单帧含标志 | 两槽含光标 | 每槽映射页数 |
| --- | ---: | ---: | ---: | ---: | ---: | ---: |
| 2560 × 1440 | 10,240 B | 192 B | 73,728 B | 14,819,328 B | 31,735,808 B | 3,874 |
| 3840 × 2160 | 15,360 B | 256 B | 139,264 B | 33,316,864 B | 68,730,880 B | 8,390 |

板级 splash 保留区为 45,088,768 字节。扣除内屏线性画面后余 21,936,128 字节，实验版低分辨率外屏区占其中的 18,907,136 字节。即使用完余量，也容不下 QHD 双缓冲或单个 UHD 压缩帧。高分辨率路径按需分配两份可分散的系统内存，每槽含 1 MiB 光标区。两槽共约 30.27 / 65.55 MiB。页表从 146 页增至 180 页，固定增加 136 KiB。两项增量合计约 30.40 / 65.68 MiB，未计生产者 IOSurface、驱动对象或分配器开销。停流并确认映射回收后释放两槽。临时切回线性画面仍保留两槽。

| DPU 地址范围，左闭右开 | 用途 |
| --- | --- |
| `0x10000000–0x20000000` | 原有 4 个内屏桌面窗口 |
| `0x20000000–0x22000000` | 原有 16 个光标窗口 |
| `0x22000000–0x24200000` | DP 压缩槽 0 |
| `0x24200000–0x26400000` | DP 压缩槽 1 |
| `0x80000000–0x100000000` | 原有恒等映射，包含启动帧和低分辨率外屏区 |

[DpWindow.h](DpWindow.h) 预留两个 34 MiB 的设备虚拟地址窗口。[DpMemory.inc](DpMemory.inc) 在 DP 输出锁内分配并固定托管页，分配与清零期间释放内屏锁。[DpBank.inc](DpBank.inc) 复核 DPU 流匹配、上下文、TTBR0、TCR、故障位和物理地址宽度。在内屏事务锁内逐页核对 4 KiB 只读映射，每槽末尾映射已有的 16 KiB 零页保护区，剩余页无效。写入后清理 CPU 缓存并重新检查映射状态。同步超时保留内存，内屏发生故障时推迟恢复共享上下文，直到外屏确认停稳并撤销映射。

双路使用同一组标志区与像素区地址，右侧从 x=1280 或 1920 开始读。双路光标仅在 DMA2 空闲时启用。CTL1 提交后同时检查两路地址、格式、步幅和光标。任一回读不符都保留前后槽。线性回退始终使用原有 A 区，4K 回退按 RGB565 容量写入。压缩底图仍需 CPU 全帧复制和缓存维护，仅按每秒 60 帧计算，UHD 每秒复制的有效数据约 2.00 GB，未计源读取、缓存及 DPU 取图。实机帧率和带宽仍需测量。

[test_windows.cpp](test_windows.cpp) 在两种翻译模式下检查启动区、分散物理页、保护页、内屏同时扫描、错误页、分配失败、TLB 超时和延迟恢复。[test_external.cpp](test_external.cpp) 验证高分辨率单路与双路切换、延迟翻转、错误回读、光标跨缝、解码故障及停流重试。240 Hz 测试检查帧缓冲翻转是否保留 DSC 配置，不测吞吐量。

## 复验

在本仓库所在目录的上一级准备以下输入，全部留在 Git 之外。

1. 按 I 版构建说明准备 `bin`、`work`、私有输入及当前树的 `y700_usb3/stock_phy.inc`。保留 I 版 `peripheral-build/i` 下的完整工作目录，包括 `combined/project.packed`、`apps-exp/VERSION` 和 `host-deps`。实验锁定此次 I 构建的哈希。
2. 将上游 v0.15.0 源码检出到 `turnip-upstream-015`。从同一发布下载 `prebuilt-manifest.json`、`erhai-prebuilt-kernel.tar.zst` 和 `erhai-prebuilt-userland.tar.zst`，放在 `turnip-inputs`。
3. 在仓库根目录执行下列命令。使用 I 版同一台 Mac 的 SDK 和 Unicorn 2.1.4。

```sh
export PATH="$PWD/../bin:$PATH"
export PYTHONPATH="$PWD/../peripheral-build/i/host-deps"
export Y700_UNICORN_PYTHON=/usr/bin/python3
bash check.sh
bash y700_dp/test.sh
python3 -B -u y700_turnipmetal/lab.py
```

主机测试覆盖 GPU 设备模型、Metal 资源依赖、回收、通知、编码变体、五种分辨率的布局边界、光标、超时与空画面。Apple Clang 下，GPU 测试仅在临时副本初始化一个占位变量并给模拟方法改名，避免 Mach-O 汇编别名重名。保留原断言、地址检查和未定义行为检查。测试没有执行真机着色器或实际显示扫描。

## 真机验收顺序

1. 单独启动内屏。检查日志中的 `Y700 UBWC VIG0/1: ready` 和 `Y700 UBWC first latch`。前者仅说明启动布局匹配，后者表示第一次压缩帧翻转已确认。记录 WindowServer 的实际分配量和方向。核对登录画面、色块、952 像素接缝、光标、四档刷新率、旋转及休眠唤醒。原生横向 3040 × 1904 输入和缩放压缩帧暂不接收。
2. 核实保留区后再连接 DP。先测 720p、1080p，检查 IORegistry 的 `ext-ubwc-active`、`ext-ubwc-fault`、`ext-front` 和 `ext-flip-failures`。验证两屏同步使用、光标、刷新率切换及热插拔，观察 GPU 错误与复制开销。CPU 复制路径的持续帧率尚未测量。
3. 先试 QHD 60 Hz，再试 UHD 30 / 60 Hz，最后试高刷和 DSC。核对 `Y700 DP UBWC` 日志的 bank 和每槽页数，查看 `ext-ubwc-iova` 是否在两个窗口基址间轮换。高分辨率的 `ext-front` 仍指向线性 A 区。检查接缝、光标透明度、热拔插、睡眠唤醒、模式切换后映射释放及内屏连续显示。确认无 SMMU、UBWC 解码或欠载错误。共享配置不匹配、分配失败或映射不可信时拒绝新压缩帧，持续收到无法显示的帧可能停在旧画面或黑屏。
