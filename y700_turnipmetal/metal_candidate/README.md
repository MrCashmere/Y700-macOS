<!-- SPDX-License-Identifier: BSD-2-Clause-Patent -->
# TurnipMetal 配对源码验证

这个目录从固定的 v0.15.0 公开源码生成临时编译器、驱动和主机测试。TM03 发布构建继续使用原有的 `texture_bundle.py`、签名及回读清单。测试不修改外部 Git 库、发布插件或缓存，不装载驱动。设备侧颜色、性能和应用兼容性均待验证。

## 快速检查

在接收仓库根目录运行。需要 Python 3.11 以上版本、Apple Clang、Metal SDK 和同级的 `turnip-upstream-015` 干净检出。

```sh
python3 -B y700_turnipmetal/metal_candidate/test_candidate.py
```

入口检查完整源码、补丁和 ABI，运行实际的 Metal 布局、读写与深度模板判断。混装负例用独立的小型文件模拟两个不同构建。原始 v0.15.0 测试继续在原上游树运行，候选层的所有改动只应用在临时副本。

## 完整离线复验

在 Apple Silicon 上准备 [TM03 驱动构建环境](../README.md#从源码重编-metal-驱动)。另需 CMake、LLVM 21.1.8 的主机头文件、静态库、llvm-as、llvm-tblgen、llvm-config、zstd 头和库，以及固定源 `pins/metal-compiler.lock.toml` 中的三份未解包源码。下列四个参数分别指向 Mesa Git 库、LLVM 主机前缀、zstd 前缀及源码压缩档所在目录。缺项或摘要不符会失败。

```sh
python3 -Bu y700_turnipmetal/metal_candidate/reproduce.py \
  "$MESA_STORE" "$LLVM_PREFIX" "$ZSTD_PREFIX" "$LLVM_ARCHIVES"
```

- `stage.py` 先校验原始输入，在原文通过校验后应用 Y700 的 texture usage 适配，再按 `series.toml` 顺序重放改动。Mesa 邮件补丁仅在副本恢复空白上下文标记，按原作者的文件字节核验。编译器、驱动共用同一棵已验证的 Mesa 和两份 ABI 头。
- `native.py` 编译实际 NIR、IR3、Turnip 后端和软件 Vulkan。设备方法由原有 fake kernel 回答。测试覆盖双图与单图的 load/store/resolve、GMEM 通道、采样压力、常量槽和动态槽。内存分配拒绝为故障注入用例的一部分。
- `reproduce.py` 另用相同源码和 Apple CLT 构建 arm64e 二进制，校验导出、架构、驱动摘要、序列化 shader 及签名前编译器和头文件组合的身份。输出末尾的键只属于这个验证组合。工具不生成安装包、插件交付物或信任记录。不得拿其中一个对象替换原有发布文件。

原始文件保留其许可证。来源、版权与第三方归属见 [NOTICE](../../NOTICE)、各差异头及 Mesa 的 `.license` 文件。

## 0.17.0 编译器和驱动覆盖

`series.toml` 区分导入前后的 `shader_abi.h` 和 LLVM 构建配方。头文件增加了线程组上限常量。CompileKey 仍为 24 字节，Arguments 为 64 字节，CompiledStage 为 512 字节。NIR 探针还核对关键字段偏移和位码版本。宿主机和目标编译器均加入 ScalarOpts、TransformUtils、Analysis、ProfileData。原 GPU ABI 保持不变。驱动的缓存身份与原 v0.15.0 插件互不通用。

- `test_candidate.py` 使用实际驱动片段验证独立深度和模板、参数数组、共享属性字典、只读纹理描述符、三维调度检查、读写屏障与相同管线并发创建。不会请求 Metal 设备。
- `occupancy-test.py` 编译 Mesa 的分配、分支汇合及实际管线选择逻辑。受分支栈限制时，变体可容纳的物理 wave 数按实际分配单位向下取整。精确尺寸变体必须同时匹配三维尺寸和纹理掩码。
- `conformance.py` 补充 32 位线程组索引、奇数位宽的带符号地址、负偏移、常量表间接寻址、复制拒绝、打包半精度和 NIR 分量限制。原编译器测试另含 8×8 SIMD 矩阵、转置、非连续步长、浮点误差与移位边界。
- `SelectedNir.cpp` 仅在主机测试库编译。它保存实际获选的计算阶段，与独立编译的完整机器码回包比对，再在 Lavapipe 上执行该 NIR。保留未优化版本的对照。运行结果不能推断真机机器码耗时。
- 背压、故障恢复、GPU 调度模型与本目录的测试相互独立。未启用 Metal 4、OpenGL/OpenCL 系统注册、窗口接口或多环调度。MLX、框架应用、设备端图形用例和真实 IPC 均待验证。

Mesa 只在 0001–0019 之上使用已逐项验证的 0020、0021、0022、0024、0025 及两项本地修订。预留的索引脏标志按既有包字段编码，打包向量按实际读取的目标前缀提取。保留每份上游邮件补丁、许可和准备后源码树封印。

## 计算屏障

0024 在命令缓冲区开始和有刷新标记的派发前要求命令处理器等待 ME。完整复验会让假内核接收两份真实的指令缓冲区，每份包含四次派发和一次写后读屏障。测试解码实际包序，要求首个派发和屏障后的派发都在 WAIT_FOR_IDLE 之后看到 WAIT_FOR_ME，两次普通连续派发没有新增等待。

本改动同时改变编译器和驱动链接的 Turnip 对象，二者同时重新核定。它没有启用硬件多环，跨任务的抢占时延须在 Y700 实测。
