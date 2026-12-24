# Y700 四代 H v0.14.8 的原生 Metal 移植 OP1

本目录属于隔离分支 `metal`，基于 H 提交 `3f359fa16c2b7eb0ffe97ef742739fb05185d8b7`。适用机型为 TB322FC，SoC 为骁龙 8 Elite（SM8750），GPU 为 Adreno 830，芯片 ID 为 `0x44050001`。本机已经完成构建、宿主回归和镜像复核。**还没有在 Y700 上启动或运行 GPU 负载。**

## 公开范围

Git 中提供板级适配补丁、构建脚本、测试和许可声明。标注 MITNC 的文件有使用主体限制，整仓为源码可见。上游许可另见 [NOTICE](../NOTICE)。预编译转色头文件由上游提供，未找到该头文件的独立再分发许可，公开补丁及源码包均不包含它。请仅在有权使用相应依赖时进行本地构建。

在干净检出中，可先执行 `python3 -B driver.py prepare` 还原驱动，或用 `python3 -B driver.py replay` 在临时目录验证。脚本会从 GitHub 读取固定版本的 BapiGso 和 deanu 源码，校验主仓库提交、目录树、补丁和外部头文件的 SHA-256。离线时可以提供本地 `bapi/` 和 `deanu/` Git 仓库，也可将经授权的原始头文件放在 `inputs/nm_ycbcr_2p_metallib.h` 替代后者。插件元数据中的补丁摘要涵盖完整本地差异，含该头文件。

## 从独立测试开始

本机构建产物放在 `release/`，与 Git 源码分开。可在该目录运行 `shasum -a 256 -c SHA256SUMS`。

| 文件名后缀 | 用途 |
| --- | --- |
| `-Standalone.zip` | 首选。保留原版 H 桌面，在测试进程里加载 OP1。按 [独立验收说明](Standalone.md) 依次进行自检、加载、设备初始化和 GPU 负载测试。 |
| `-Native.zip` | 本机专用的系统替换实验包，含私有固件和校准数据。无旧驱动回退，可能黑屏或无法登录。请先备份并完成独立验收。 |
| `-Source.zip` | `driver-source/` 是已应用适配的上游源码快照，排除外部转色头文件和预编译测试数据。`H-to-OP1.patch` 可在干净的 H 提交上用 `git apply` 应用，包含集成工具和 `OP1.patch`。 |

系统实验包保持 H 的启动参数、内核、设备树、Data、传感器校准和 Apple 信任模块不变。在 Project 中替换系统插件、去掉 Turnip 运行库，加入发布标记和系统探针，更新项目自身的可执行文件记录。未包含 G11 或 G12 驱动。系统自报版本仍然是 H，可通过插件的 `Contents/Resources/gpu-build.json` 中的 `revision` 和 `io` 分辨 OP1。

## 驱动选择与改动

- 主体取自 [BapiGso 的 A830 开发分支](https://github.com/BapiGso/NativeMetal/tree/1051572d4bfa74392c88fd4aa8f4db662156150e)。[上游移植讨论](https://github.com/UniXNU/NativeMetal/pull/93) 和 [一加平板的早期测试](https://github.com/yzddmr6/onepluspad-2pro-macos/issues/432#issuecomment-7936267926) 可供参考。其他机型与早期提交的运行结果不能证明这个版本在本机稳定。
- [OP1.patch](OP1.patch) 固定使用 Sm8750Gpu 的直连接口，拒绝芯片不符、ABI 版本不兼容以及异常长度的应答。只使用图形方法 1 至 16。构建启用 A8XX 命令编码、AIR 到 NIR 和 IR3 编译，处理管线变体复制问题。
- 从 [deanu 的双平面转色改动](https://github.com/deanu/NativeMetal-A830/commit/79a78a9dbb47d3addc20ba3a8b2ee73a45694ce2) 移植 WindowServer 的 YCbCr 处理，对设备区分缓存，在绑定纹理时复查变化。转色使用上游预编译 AIR。生产者同步、同一表面复用和缓存刷新仍可能影响真实壁纸。详见 [来源与许可](THIRD-PARTY.md) 和 [第三方声明](NOTICES.md)。
- 原版 H 的打包检查默认继续拒绝实验图形文件。只有 OP1 构建进程登记的精确文件清单可通过该检查。所有构建和校验脚本都不写实体设备。

## 本机复现

在本目录执行。依赖完整 Y700 工作区、Apple Silicon、macOS SDK、Python 3.11 以上、Rust stable 和带 rust-src 的 nightly，以及已准备的离线依赖。上游工作副本、编译器缓存和私有镜像均未纳入 Git。

1. `../../bin/python3 -B driver.py prepare` 从本地 `bapi/` 或 GitHub 固定提交生成 `native-metal/`，校验 Git 树并应用补丁。已有目录只核验，不覆盖。用 `driver.py replay` 在临时目录重放补丁。
2. 本机 `native-metal/build/` 已备有 `mesa-arm64e/src`、`mesa-arm64e/build` 和 `mesa-host/build`。新环境需要另行准备 [Mesa 补丁](https://github.com/Xran66/Y700-macOS/tree/294c140a861aa4d09e6a4e0fb2c5a7c3ba032fef/native-metal/patches/mesa-a830) 和 [构建脚本](https://github.com/Xran66/Y700-macOS/tree/294c140a861aa4d09e6a4e0fb2c5a7c3ba032fef/native-metal/tools) 中的 `build_mesa_macos.py` 与 `build_mesa_host.py`，分别构建和放置两种架构的静态库。原始测试着色器见 `fixtures/a830_suite.metal`，使用 Xcode 的 `xcrun metal -std=metal3.0 -c` 和 `xcrun metallib` 编译测试库，或从本机独立包取出，放到 `native-metal/build/suite/a830_suite.metallib`。测试依赖与 `driver.py` 中 SHA-256 一致的编译产物，其他工具链输出可能不同。
3. 仅系统打包依赖本机原版 H 的 EFI 和 SHA256SUMS。保持其目录结构放在 `inputs/h/`。脚本核对固定的 H 内核、BOOT.BIN 与固件版本，并要求校准文件同时匹配 H 清单和工作区 `../../peripheral-build/private/erhai-sensors.pack`。通用驱动还原和独立测试不需要这些私有文件。打包依赖完整 H 工作区的构建工具和原版输入，公开仓库无法单独生成本机系统包。

```sh
bash build.sh arm64e
bash build.sh arm64
bash test-pm4.sh
bash backend/test.sh
bash check-bundles.sh
bash test-host.sh
bash probe/reference.sh
bash probe/test.sh
bash probe/system-build.sh
../../bin/python3 -B standalone.py
../../bin/python3 -B backend/check_kc.py
../../bin/python3 -B image.py Native
../../bin/python3 -B image.py verify
../../bin/python3 -B source.py
(cd release && cat *.zip.sha256 > SHA256SUMS && shasum -a 256 -c SHA256SUMS)
```

`image.py Native` 使用 hdiutil 临时挂载新建的 APFS 文件副本。`image.py verify` 只做解包复核。`source.py` 在提交本分支后运行。`dry-fit.py` 是可选的容量与撤销演练，要求本机已有的 G11 FAT32 回读副本，仅在临时文件上操作。

## 验证范围

| 检查 | 本机结果 |
| --- | --- |
| Rust | 4 个包共 129 项通过，包括 XNU 后端、schema、metal-plan、FFI。 |
| PM4 与 ABI | ASan 和 UBSan 下 39 条 PASS。H 的 Sm8750Gpu 有 17 条分派记录。软件模拟客户端在槽 0 和 4 各提交两次，释放后无缓冲对象残留，6 种异常均被拒绝。 |
| Objective-C++ | 宿主测试 52 条 PASS。使用上游模拟设备，映射内存的部分拷贝走宿主 CPU 路径。真实 BC7 非对齐拷贝需在平板运行 `bc7` 验证。 |
| 着色器和显示指令 | arm64 与 arm64e 的 7 份 IR3 一致。横竖屏指令分别重复 120 次。Apple M4 参考测试中，8 位及 10 位色条各检查 7168 像素。 |
| 系统包 | 解包后核对 141 项文件哈希、两个可执行文件签名和 7 份 IR3，复查 H 内核与非图形内容。 |

目标设备仍需检查冷启动、锁屏动态壁纸、App Store 轮播、视频、窗口重绘、睡眠唤醒及 GPU 页故障与恢复计数。测试发现超时、闪烁或错误恢复时停止，保留日志并恢复同机备份。
