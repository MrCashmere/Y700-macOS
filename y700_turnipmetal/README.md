# TB322FC 的 TurnipMetal 合并实验

基线为 [Y700 I v0.14.9](https://github.com/MrCashmere/Y700-macOS/commit/5ec89c0fac51f32ab9265ff08a7682025e01b318)，图形栈固定到[一加 v0.15.0 预览版](https://github.com/yzddmr6/onepluspad-2pro-macos/releases/tag/v0.15.0) 的 [c5dee36](https://github.com/yzddmr6/onepluspad-2pro-macos/tree/c5dee36fa8637bc6b558168fc0609f5ae8750547)。

**仅供离线测试。** 实验版已接入内屏原生分辨率的 UBWC 扫描，尚未在 TB322FC 实机确认亮屏。脚本丢弃实验内核与临时文件树，不生成 BOOT.BIN、不连接设备。主线打包仍要求原来的 NativeAdrenoMetal。

## 已合并的部分

- [lab.py](lab.py) 先核对发布清单和两个压缩包的哈希。在 I 版项目文件树副本内，整包替换旧插件及其 Vulkan 库，保留新插件配套的编译器、缓存标识和签名。更新 Y700 原有路径下的探针，确认固件加载器相同。逐文件比较，限制变更范围。实际装入系统前还需要处理项目镜像、签名清单及回读验收。
- 先复现 E 和 I 内核，再把 I 的完整 GPU 模块替换为上游 50 个已构建的对象和描述文件。旧 GPU 的稀疏空闲调度未移植到新版。保留联想板级电源、DPU、面板、DP 输出、USB、音频等实现。重新链接并回读 AGXAccelerator 的插件名、主类和 IOSurface 依赖。
- [display.py](display.py) 在临时目录重建内屏及外屏显示驱动。内屏通过源码调用原有 60、90、120、165 Hz 切换和光标统计，编译时校验 I 版的字段布局。两个显示实例都在复制线程用 [GpuFrame](https://github.com/yzddmr6/onepluspad-2pro-macos/blob/c5dee36fa8637bc6b558168fc0609f5ae8750547/drivers/soc/gpu/GpuFrame.h) 等待当前底图及叠加层，超时、无服务或压缩布局不支持时跳过帧。回退到上一帧时再次检查该帧。
- [Frame.h](Frame.h) 与上游 Metal 端共用 [SurfacePixels.h](https://github.com/yzddmr6/onepluspad-2pro-macos/blob/c5dee36fa8637bc6b558168fc0609f5ae8750547/drivers/common/include/SurfacePixels.h)。同一像素格式可能有两种布局。以 1904 × 3040、单平面 AGX、偏移 0 为例，紧凑线性像素占 23,152,640 字节。当分配量达到 23,445,504 字节，生产者可能改用 UBWC。这是构造样本，还没有本机 WindowServer 的分配记录。

## 内屏

[panel.py](panel.py) 从 I 版重编 DpuFlip，将上游 [DpuUbwc.h](https://github.com/yzddmr6/onepluspad-2pro-macos/blob/c5dee36fa8637bc6b558168fc0609f5ae8750547/drivers/soc/display/Sm8750Dpu/DpuUbwc.h) 的配置与 Y700 双路扫描结合。要求 CTL0、VIG0 和 VIG1 各在正确位置，两路各 952 × 3040，源横坐标分别为 0 和 952。两路共用标志区及像素区起点，行距分别为 128 和 7680 字节，标志区共 98,304 字节。保留原有 DMA4 光标、刷新率、SMMU 生命周期和空闲统计。

只接受 GPU 已完成、无缩放或裁切的单平面 AGX `&BGA`，沿用 `yf` 和 `yl` 开关。V5 请求使用私有格式标识，旧消费者会拒绝。解码出错后，在下次请求或巡检时回到启动帧并停用压缩翻转，线性路径仍可用。压缩画面不交给 CPU 行读取和线性截图。用 [test_panel.cpp](test_panel.cpp) 驱动重编后的翻转引擎，检查寄存器、映射边界、拒绝路径、延迟生效和解码故障。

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

## 下一步

先核实 TB322FC 的实际分配量和两种朝向。内屏需按联想两路扫描的分割位置、步幅和元数据地址验证压缩扫描。外屏现有 CPU 复制只能读线性行，须先获得已完成的线性副本，或实现独立 DPU 扫描。可参考[上游对外接显示的说明](https://github.com/yzddmr6/onepluspad-2pro-macos/pull/533#issuecomment-8024233918)。两条路径均需验证冷启动、登录、光标、旋转、刷新率切换、休眠唤醒、热插拔及 GPU 错误计数，之后才能评估是否并入主线。
