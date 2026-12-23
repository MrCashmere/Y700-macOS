<!-- SPDX-License-Identifier: LicenseRef-MITNC-1.0 -->
# F1.1 的 I3 内核统计

保留原 E 内核的镜像没有新增这三行。只有单独重建并核验完整内核后，读取 machdep.sm8750_cpuidle 才可能看到 irq8、ddr1 和 core3。它们分别记录八核合计 IRQ、DDR 模式统计和逐核 IRQ、WFI、ret、cl5、cl5 denied/rejected。DDR 数据只接受连续两次一致的快照。记录可因空间不足、内核未就绪或读数不稳定而缺失，缺失不能算作零。此项只增加按需统计，不调频，不改中断和休眠路径。

[补丁](arm64-y700-cpuidle.patch)基于 display-i3/02-xnu-ddr-core.patch，遵循上游 [APSL-2.0](../y700-macos/LICENSES/APSL-2.0.txt)。在已检查 n 大于零且小于缓冲区长度后，用显式 size_t 转换消除内核 Clang 警告。测试会反向核对原件的 SHA-256。

## 离线验证

在 latest 目录运行 bash y700_idle/test.sh。测试使用临时目录和上游真实的内核输入哈希计算逻辑，先还原 SM8750 PM 和 RPMh 文件，再验证补丁应用和回退。主机测试用模拟寄存器与 CPU 数据运行补丁前后的报告函数，另以 arm64e 编译独立报告函数。私有 E 文件存在时会校验原内核、参考 KC 以及不符合条件的候选均被拒绝。无需联网或连接平板。这个测试对象不能用于链接发布内核。

## 有完整内核构建环境时

需准备上游 [构建说明](../y700-macos/docs/BUILD.en.md)所述的 x86_64 Linux 容器环境、iPhoneOS26.5.sdk、KDK 25F84 或已核验的对应缓存、Apple XNU 12377.121.6 与锁定的构建依赖。以下命令使用全新的独立目录。INPUTS 应指向上游构建器所需的本地输入，BUILD_ROOT 应位于空间充足的外部构建卷。上游构建器可能下载缺少的依赖。

    python3 -B y700_idle/prepare.py "$BUILD_ROOT/sources"
    python3 -B "$BUILD_ROOT/sources/tools/build" kernel --inputs "$INPUTS" --output "$BUILD_ROOT/product"

prepare.py 在副本中初始化空 Git 仓库以支持上游的 git ls-files 输入枚举，并把补丁追加为第 163 项。上游构建器使用自己的 xnu-tree sync 生成完整 XNU。派生内核输入戳为 b635c19397e8ab07972188f756a729f670e9535d6f5bfc24c9ebb7a7ba70af1d。它与整核文件 SHA-256 含义不同。

仅在 combined 的 E 参考 KC 字节比对成功后调用 stage_after_reference(w, base)。默认保留 E 的 kernel.macho。启用时同时提供 Y700_I3_BUILD 和 Y700_I3_SHA256，前者为上述 product 目录的绝对路径，后者为独立审核后的 builder/out/k27/kernel.macho 的 SHA-256 小写十六进制值。任何不一致都将中止。只替换临时副本，随后仍需通过完整 KC 链接、标记检查和启动验证。

当前离线验证没有完整 XNU 依赖，未验证整核构建、候选 KC 链接或实机读数。E 中的 sm8750_idle 和 sm8750_rpmh_stats 是内部符号，不能直接用普通驱动读取。
