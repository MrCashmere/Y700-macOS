# TurnipMetal 独立增量：三个值得回移的图形改动

本次从 Y700 源码默认 1.0.0 的 `50656e53bf1ab29b49498a88852f9911c3e907ae` 开始。比对的是[独立 GPU 栈的 12 个提交](https://github.com/yzddmr6/TurnipMetal/compare/ccfdb6065efaf92800ea349ca9f4d16937202f92...20f51840c8c2849e208c6e60def9065c5ec51d14)，不是给 Y700 整机升到另一套镜像。参照同板项目的 [PR #33](https://github.com/chenyuhao0628/legion-y700-gen4-macos/pull/33)，这里没有取用它的系统包或改版本号。每项证据强度不同：

| 改动 | 取舍 | 本轮验证 |
|---|---|---|
| [69cf409](https://github.com/yzddmr6/TurnipMetal/commit/69cf409eadbffdcd35268592f63ed16ad1ead77b) 堆上的纹理缓冲 | 合入纹理容量计算、底层缓冲分配/归还和拷贝方向。普通有图像的纹理保持原路径。 | 提取 Heap / Texture / Transfers 的生产逻辑，720 个主机断言及字节比对，0 不符。未跑 Apple API 或 GPU。 |
| [3d8da0e](https://github.com/yzddmr6/TurnipMetal/commit/3d8da0e653593ddb9c5ad6661829f5887e0c2062) 大顶点偏移 + [20f5184](https://github.com/yzddmr6/TurnipMetal/commit/20f51840c8c2849e208c6e60def9065c5ec51d14) 间接命令限制 | 两者成对回移。用绑定基址承接大偏移，不扩大硬件的 12 位属性字段。对自带顶点缓冲的间接命令不假装支持这种重映射。 | 同一 CPU 回放 1,271 个断言：老实现 338 处不符，新实现 0 处不符。不是渲染帧对比。 |
| [b35de75](https://github.com/yzddmr6/TurnipMetal/commit/b35de75e3294ba58aa89dd77e4885c1593b0ba4d)、[45ce9ba](https://github.com/yzddmr6/TurnipMetal/commit/45ce9ba5fa0641f44d81debe1f33a070a7a8080c) NIR 分支复制传播 | Mesa 补丁 0058、0059 追加到既有 FC 补丁之后。及时释放分支复制表；写入时仅处理内存模式可能别名或依赖内存源的复制项。 | 从同一固定 Mesa 源码构建两个真正的 NIR 优化器，每个有效 shader 对比 6 份序列化输出。大样例中位峰值 405,156→8,184 KiB。 |
| [7c60417](https://github.com/yzddmr6/TurnipMetal/commit/7c60417d1485528f45c4a184ac3dc10c4eb59256) 空 shader copy | **不重复合入**。FC 的 9001 已有同一 `tu_upload_variant` 长度保护，且另外包含两处本地改动。 | 核对函数 hunk 和完整 9001 的 SHA-256。未在此轮重做旧修复或运行故障复现。 |

## 接入点与界限

- `metal4.stage` 调用 [graphics101.stage](graphics101/__init__.py)，从已配对的旧 GPU 源树选择性回移。对 8 个驱动文件先检查旧 SHA-256，应用 2 个驱动补丁，再校验每个新文件与上游目标树字节一致；现有 FC Metal4 定制在其他文件。Mesa 的上游 52 项仍在，先保留 9001，再追加 0058/0059。两项 Mesa 补丁、驱动补丁和 9001 的摘要见 [manifest](graphics101/manifest.json)。不替换 OnePlus 系统、Mesa 的基线或历史打包路径。
- **堆纹理**：生产路径使用缓冲的尺寸/对齐，而不为 texture buffer 创建 image。测试提取生产 `forEachGap`、`place`、`vacate`、`heapBufferSizeAndAlign`、纹理 alias 分支和双向 transfer 分支。覆盖 automatic/placement 两种位置方式、两个资源选项值、1/2/4/8/16 字节 texel、宽 1/31/257、三处并存区段；别名子视图不释放所有者，所有者归还后可在相同偏移重新分配。写入和读回分别与独立整段 RAM 期望值比，不忽略两侧字节、子视图偏移或非零 texel 起点。锁、实际 Vulkan 内存、ObjC 消息派发、像素格式查询和 private/shared 分配器由宿主适配器替代，不是设备存储模式或同步测试。没有在旧版主动触发异常。
- **顶点**：生产 `vertexInput`、`Draws::bindVertexBuffers` 与间接准入条件的 C++ 回放。边界 4094/4095/4096/4097，另有 0/2/8192；同源和多源、固定/动态 stride、两次不同绑定的 draw、31 个 Metal 槽加第 32 个 Vulkan 槽。用 31 组不同 RAM 数据和独立字节公式核对顶点 0/1/7，另核对剩余可用跨度和地址。不把越过 4095 的值送给硬件；老版不符合条件只记 mismatch。8 个间接准入真值组合不是原生 ICB 回放；带大偏移且命令自带顶点数据仍是明确不支持的组合。
- **NIR**：在 release 配置编译 Mesa 的真实 `nir_opt_copy_prop_vars`；使用固定的私有数组和只写全局内存的条件分支，最后保留依赖输入的读取结果。优化器只分析 IR，样例不执行 GPU 内存地址。所有 Vulkan/Gallium web 下载和硬件后端均不需要；显式启用 NIR 库以免误链空壳。旧分支/新分支除两项被测补丁外使用相同构建选项。该样例不覆盖所有内存别名，也不证明游戏、完整 AIR→GPU 编译链、shader 缓存或 GPU 驻留的内存改善。

### NIR 对照：这是真实 pass 的进程内存，不是 Y700 实机内存

Linux x86_64，GCC 14.2.0，Meson 1.13.1；每组每边独立运行 3 次，交替次序。在 pass 完毕、输出序列化之前读取 Linux `VmHWM`（KiB）。表中给出中位数；每组的 6 个 NIR 输出大小和 SHA-256 完全一致。小样本波动不作性能承诺。此 release 构建不带 sanitizer，顶点/堆的 ASan 与 UBSan 另测。

| 私有数组元素 × 分支 | 旧峰值中位数 | 新峰值中位数 | 实际序列化字节 |
|---:|---:|---:|---:|
| 32 × 0 | 1,804 | 1,816 | 1,676 |
| 128 × 16 | 2,320 | 2,032 | 6,288 |
| 512 × 64 | 7,984 | 2,644 | 23,184 |
| 3,000 × 800 | 405,156 | 8,184 | 173,456 |

大样例 SHA-256：`7dcd1b52c332891f34071c51141266a41d0ac635c4bc32f0e9bb887208448bb0`。各独立进程的原始样本与其余摘要见 [coverage/graphics101.json](coverage/graphics101.json)。

## 离线复验

从 Y700 仓库根目录运行。先准备 [inputs.toml](inputs.toml) 指定的三个**公开源码** Git 副本；Y700 自己的 checkout 要包括过去图形测试使用的固定历史对象（只有最新一个提交的浅克隆不够）。两个输出目录均选新目录。无需连接设备。

```sh
python3 -B -u y700_turnipmetal/lab.py \
  --system /abs/oneplus-source --turnipmetal /abs/turnipmetal-source \
  --metal4-out /abs/new-metal4-results

python3 -B y700_turnipmetal/v100/graphics101/nir-compare.py \
  --mesa /abs/mesa-source --turnipmetal /abs/turnipmetal-source \
  --out /abs/new-nir-comparison
```

第一个入口同时保留既有 90,000 组范围、53 项绑定和 1,784 项 descriptor 复制测试。图形回放使用 C++20、ASan/UBSan；本次 ptrace 宿主不支持 LeakSanitizer，故运行时使用 `ASAN_OPTIONS=detect_leaks=0`，未声称验证泄漏。第二个入口是按需的 Linux 测量，不把耗资源的双重 Mesa 构建强加给日常图形 smoke test。需要本地可用的 Git、Meson、Ninja、C/C++、Mesa 的 Python 构建依赖。运行后保留测试输入、两份独立程序和每份原始 NIR。

上游驱动补丁保留作者与 BSD-2-Clause-Patent [版权声明](graphics101/BSD-2-Clause-Patent.txt)；Mesa 两项保留原补丁和 MIT sidecars。未把全套第三方材料改授本地协议。本次没有制作镜像，也没有验证实机 Metal/RealityKit、原生 Objective-C++ 驱动链接或整机兼容性。
