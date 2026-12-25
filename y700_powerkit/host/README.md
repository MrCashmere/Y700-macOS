# macOS 虚拟机的 USB 测试依赖

如果 Apple Silicon 虚拟机在 Unicorn 2.1.4 的 `uc_mem_map` 中触发 `SIGILL`，且故障指令是 `init_cache_info` 读取 `CTR_EL0`，可选用本目录的离线构建。正常运行官方包的主机可以沿用原配置。

Unicorn 内置的 QEMU 在 macOS 上先查询 `hw.cachelinesize`。受限环境可能拒绝这次查询，随后读取 `CTR_EL0` 又可能触发虚拟机异常。脚本仅修改临时副本中的 `src/qemu/util/cacheinfo.c`，保留运行时查询，查询失败时使用同一台虚拟机测得的值，并关闭 Apple 平台的寄存器读取分支。生成的库只包含 ARM64 模拟器，供主机测试使用。

## 离线输入

准备原生 arm64 macOS、Xcode 命令行工具、`/usr/bin/python3` 3.9 或更新版本、CMake、Ninja 和 pkg-config 或 pkgconf。脚本不会联网、安装全局依赖或替换 I 版文件。

输入可以是本地 [PyPI 源码包 unicorn-2.1.4.tar.gz](https://files.pythonhosted.org/packages/b2/1b/b4248aa8422e86de690cf8e85cf8feae4c33405a097d1ebe71570bdaa6f5/unicorn-2.1.4.tar.gz)，也可以是该包原样解压出的 `unicorn-2.1.4` 目录，内含 `src` 和 `unicorn`。请保留干净副本，额外的文件也会导致校验失败。

| 校验对象 | SHA-256 |
| --- | --- |
| 原始压缩包 | `00567a70e323f749b419cd86bee4f9115beab7ebba32194581c090cbb7c59cff` |
| 两种输入共用的源码树 | `bb7a829cbb0d156731c2714573b1da6da33893bd7b0e1e74d2e747f37eaefd74` |

源码树摘要按相对路径排序，逐个拼接 UTF-8 路径、一个零字节和文件的 32 字节 SHA-256，再计算整体 SHA-256。符号链接会被拒绝。

## 使用

在仓库根目录执行。完整链接仍需要 [I 版和 TurnipMetal 本地输入](../../y700_turnipmetal/README.md#完整离线链接)。以下示例在子 shell 内设置变量，退出时恢复之前的环境。

```sh
(
    set -eu
    src="$HOME/Downloads/unicorn-2.1.4.tar.gz"
    deps="$(/usr/bin/python3 -B y700_powerkit/host/unicorn_vm.py "$src")"
    export Y700_UNICORN_PYTHON=/usr/bin/python3
    export PYTHONPATH="$deps" LIBUNICORN_PATH="$deps/unicorn/lib"
    export PATH="$PWD/../bin:$PATH"
    python3 -B -u y700_turnipmetal/lab.py --powerkit safe
)
```

若构建时也无法读取缓存行大小，请在同一台虚拟机可正常查询的终端执行 `/usr/sbin/sysctl -n hw.cachelinesize`，将实测字节数作为 `--cacheline` 传给脚本。例如本次测得 128，可在命令中将 `unicorn_vm.py "$src"` 改为 `unicorn_vm.py "$src" --cacheline 128`。若系统能直接查询且参数与结果冲突，脚本会退出。

脚本运行上游 `test_arm64`，再用系统 Python 核对动态库路径、映射内存并模拟执行一条 ARM64 指令。成功时标准输出只有 `/private/tmp/y700-usb-unicorn-*/host-deps` 的实际路径，源码副本和编译目录会被清理。临时依赖可供后续构建复用，系统清理临时目录后需重新生成。

示例中的链接步骤会运行原有 `isochronous_completion.py`，不发布 EFI 文件，不访问平板。模拟结果仅用于验证主机端 USB 测试，外设和休眠行为仍需实机验收。
