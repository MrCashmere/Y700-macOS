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
| DP 2560 × 1440 和 3840 × 2160 | 原有线性 BGRA 和 RGB565 | 线性模式启动、拒绝压缩翻转 |

[external.py](external.py) 仅修改临时目录内的外屏驱动。[ExtPresent.inc](ExtPresent.inc) 在 GPU 完成后检查映射范围，向 DP 服务同步借出像素和可见光标的数据。[Dma.inc](Dma.inc) 在锁内核对代次、时序、槽位、管线占用及共享 MDSS 配置。底图按原始字节复制一次，包括标志区和补齐的图块。光标单独裁切到槽尾，最大 512 × 512。管线和寄存器位置对照 [Linux SM8750 DPU 目录](https://github.com/torvalds/linux/blob/master/drivers/gpu/drm/msm/disp/dpu1/catalog/dpu_12_0_sm8750.h#L83-L96)及 [SSPP 定义](https://github.com/torvalds/linux/blob/master/drivers/gpu/drm/msm/disp/dpu1/dpu_hw_sspp.c)。DP 只读共享配置，内屏尚未设置且现有配置不匹配时拒绝压缩翻转。UBWC 是帧缓冲压缩，DP 链路的 DSC 保持原有逻辑。

1080p 压缩帧需 8,392,704 字节，比紧凑 BGRA 多 98,304 字节。仅实验编译启用 `Y700_TURNIP_DP`，将 [DpExt.h](../y700_dp/DpExt.h) 的两个槽位起点调整为 `0xfe0f8000` 和 `0xfe9fc000`，每槽 `0x904000` 字节。槽位都在内屏末尾 `0xfde14800` 与保留区末尾 `0xff300000` 之间。普通 I 版仍使用 `0xfe328000` 和 `0xfeb14000`。**实机前仍须核对新增区域的 DPU SMMU 恒等映射及固件占用。**

CTL1 翻转超时后，禁止写入两个槽位，直到确认延迟生效或旧输出停稳。DMA0 报解码错误时，下次提交恢复线性配置。若输入仍压缩，先切到清零的线性帧，重新设定模式前拒绝继续解压。停稳后清理旧压缩数据。[test_external.cpp](test_external.cpp) 同时运行复制线程的提交方法与 DP 输出代码，模拟 IOSurface、时钟、内存和寄存器，覆盖缓冲区边界、过期提交、光标冲突、延迟生效、停机失败、拔线和回退。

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
3. 检查高分辨率线性回归。QHD 和 4K 的压缩双缓冲放不进当前保留区，需要另行评估映射方案。若系统持续只提供不受支持的帧，可能停在旧画面或黑屏。
