<!-- SPDX-License-Identifier: LicenseRef-MITNC-1.0 -->
# TB322FC 公开源码复验

从干净的完整 Git 检出运行。使用 Apple Silicon Mac、Xcode 命令行工具、Python 3.11+、Git、Bash 和 patch。输出目录须为仓库外的新目录。建议使用虚拟环境安装[视频测试](../y700_turnipmetal/media_tests/README.md)依赖。已有兼容的 FFmpeg 时，可设置 `IMAGEIO_FFMPEG_EXE` 指向其绝对路径并跳过安装。

```bash
python3 -m pip install --only-binary=:all: --no-deps imageio-ffmpeg==0.6.0
python3 -Bu y700_ci/run.py ../tm03-host-results
```

[工作流](../.github/workflows/tm03-host.yml)只授予仓库读取权限。程序在临时目录按当前提交检出本项目，并按[锁定记录](baseline.toml)检出 v0.15.0 与既有 elden 板级源。优先使用仓库同级的 `turnip-upstream-015`、`chenyuhao0628-legion-y700`，不存在时仅向 GitHub 取对应的公开提交。已有目录缺少固定提交会失败。保留板级补丁摘要验证。未使用外部 Toolkit 或整套补丁。

[套件清单](suites.toml)是执行入口。每次重新生成所需板级头文件，分组运行上游原版、仓库检查、02 对照、03 基础版、外设、PowerKit。上游条目在独立空目录中编译并执行，使用 ASan 和 UBSan。已有组合脚本继续按原顺序自行编译并运行模型，按一次集成检查记账，报告中标记为 `integrated`。保留原脚本的 sanitizer 选项，其中 GPU device 模型关闭 leak 检测。Swift、Python 和部分旧版检查不适用双 sanitizer。

查看输出目录中的 `report.json` 和同名日志。报告记录实际源码提交、工具链、清单摘要、各项耗时和状态。编译失败的测试不会启动。缺失、超时、跳过、失败、空会话或记录不全均不能通过。测试数以本次执行清单为准，不能从文档或其他项目的套件数推断。

[故障测试](test_gates.py)构造错误源码、失败进程、超时、缺少测试和错配镜像，检查过期稳定字段与证据等级。用 02、03 两条路径生成基础版和 PowerKit 四档参数，分别送入 Python 构建校验和 Swift OTA 解析器。原 `check.sh`、模块与签名验证继续独立执行。

## 本地第六轮镜像

具备 [I 工作目录和本地依赖](../y700_turnipmetal/README.md#完整离线链接)时，可在同一仓库单独执行以下命令。日志留在本机。

```bash
python3 -Bu y700_ci/readback.py ../turnip-build/TB322FC-TM03-offline-06
```

先按已记录的五份 BOOT.BIN 摘要识别正确的档位，再使用原回读入口核对镜像、内核、Project、传感器与签名，并对这五份文件执行离线 OTA 测试。新构建的 APFS 元数据和哈希可能变化，请使用[对应构建的回读命令](../y700_build/README.md#如何确认重建结果)。公开测试不读取这些文件，不连接平板。主机、离线回读、实机启动与各功能实测分别留证。

## 来源

测试组织参考 [Legion ea8fc7f](https://github.com/chenyuhao0628/legion-y700-gen4-macos/commit/ea8fc7f7f26f92e9675e813bb4f8d2db271a5e48)。本仓库直接调用固定提交的 `tests/host-tests.toml` 和已有 overlay，未复制其运行脚本。上游与板级源沿用各文件原许可，参见 [NOTICE](../NOTICE)。
