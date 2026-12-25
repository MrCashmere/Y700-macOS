# 给 Dots 的任务说明

请在你自己的电脑上从空目录构建 Y700 Gen4 国行 TB322FC 的 TurnipMetal 03，并核对已解锁 BL、原厂 Android 全量首装所需的 9008 输入。覆盖 12 GB、16 GB 内存与 256 GB、512 GB、1 TB 存储的六种组合。无需连接设备或执行刷写。

1. 新建空父目录，运行 `git clone --single-branch --branch main https://github.com/MrCashmere/Y700-macOS.git latest`。进入 `latest`，记录 HEAD，确认该提交的 `y700_turnipmetal/lab.py` 支持 `--tm03`。若 main 暂未收录该版本，记录缺失项并请求已发布的 03 提交号。阅读 [y700_build/README.md](README.md) 和 [NOTICE](../NOTICE)。核对构建实现提交 `7033734b23126da9a0611a5fe7b6503a01c78e04` 在历史中。使用完整 Git 历史，不引入作者的工作目录或预制 E/I 文件。
2. 记录系统、架构、Python 和工具版本。运行 `bash check.sh`、`python3 -B y700_build/test_build.py` 和 `python3 -B -u y700_build/pipeline.py fetch`。分别报告测试通过、失败和未运行。Debian x64 可以完成公开检查和数据核对。请在你有权使用的 Apple Silicon Mac 上执行完整构建。没有 Mac 时明确标记镜像未构建，继续其他独立检查。
3. 仅使用本机有权使用的原始 v4 Darwin 文件及配套 TB322FC 厂包，按 README 运行 `import`、`check`、`all --offline`、`verify --offline`。不要导入旧 Android 引导、身份信息或其他平板的校准数据。原始输入缺失时列出缺件、预期摘要与受影响阶段，不用空文件或修改检查器代替。
4. 运行 `python3 -B y700_build/full.py matrix`。如有原厂 GPT、完整系统盘、维护程序和本机匹配的独立引导，按 README 运行 `audit`，区分实测存储几何、推算和实机启动。仅在全部检查通过后运行 `pack`，输出仅供本机使用的首装输入归档。禁止把这些输入、旧版升级 ZIP 或 BOOT.BIN 标为可刷机包。
5. 最后给出源码提交、运行命令、E/I 内核摘要、实际生成的文件名、大小和 SHA-256、六规格结果、仍缺的首装步骤及错误摘要。设备原始备份、安装归档和固件均保留在本机，报告去掉序列号、设备 GUID、账户名和本机绝对路径。
