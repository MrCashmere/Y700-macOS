# TB322FC 从空目录重建 TurnipMetal 03

**构建的终点是通过回读的 Darwin 启动文件。** 首装验收目标为已解锁 BL 的国行 TB322FC 从原厂 Android 全量安装 macOS。下文另列系统盘、原厂分区表和独立引导的检查。当前缺少两档内存的首装引导验证和两档容量的原厂 GPT 样本，尚无可直接交给 9008 工具刷入的通用包。

[给 Dots 的任务说明](DOTS.md) · [本地输入清单](#本地输入) · [构建步骤](#在空目录构建) · [原厂首装检查](#原厂首装检查)

## 本地输入

重建不再需要其他人的 E、I、`project.img`、`work/`、G3–G5、`persist.img` 或旧电脑上的编译器目录。**只有 GitHub 和原厂 Android ROM 仍然不够**。必须有自己可用的原版 v4 Darwin 文件，里面包含本次构建所需的系统层、Project 资源、固件和固定的 Data 卷大小。不要使用 E、I 或刷过机的个性化备份替代。

在仓库外准备下列文件，示例用 `/path/to/local-inputs`。可在同一目录使用对应文件的本地链接。导入程序只复制选定文件。

| 本地文件 | 用途和要求 |
| --- | --- |
| `BOOT.BIN` 或 `esp.template.fat` | 原始 v4 的 `EFI/DARWIN/BOOT.BIN`。两者同时存在时优先读取前者。该文件 SHA-256 必须为 `507f92f1188444fa7ebf665f427ea7dbe5fec8dff48965217500fe3c13e20956`。不读取旧包的 Android 引导。 |
| `vendor_boot.img` 和 `dtbo.img` | 匹配 TB322FC 厂包的两份镜像。用于 USB PHY 和设备树检查。 |
| `vendor.img` 或 `super_7.img` | 匹配的、可被 7zz 直接读取的 vendor 文件系统。仅取传感器配置、马达波形、扬声器 ACF 和 SKU2 ACDB。整个动态分区 super 镜像不能直接替代。 |

[导入程序](pipeline.py)校验原始文件和音频摘要，[传感器生成器](factory.py)校验原厂配置、291 组默认值生成的完整包和马达波形。默认值没有本机校准精度保证。输入和输出全部留在本机，遵守 [NOTICE](../NOTICE)。不要上传合成镜像、系统盘、厂包、设备分区表或未经脱敏的构建日志。

## 在空目录构建

TM03 的首次构建需要[重编 Metal 驱动的工具链](../y700_turnipmetal/README.md#从源码重编-metal-驱动)。在运行 `tm` 或 `all` 的 Python 环境中准备这些依赖。编译在独立进程中进行，使用调用者的环境。I 的 Unicorn 依赖仍由原构建流程加载。

显式 `fetch` 会把固定的 Mesa 提交取到上一级 `cache/`。离线使用时，脚本会检查本地 Git 对象并确认能完整展开。`tm` 和 `all` 用同一份输入生成按摘要命名的驱动缓存。已有文件摘要不符时会报错并保留文件。仅构建 E、I 或回读旧包时无需新增的 Mesa 输入。

完整链接和回读使用 Apple Silicon Mac、macOS 26.5 Kernel.framework 头文件、Xcode Command Line Tools、Homebrew、Python 3.11+，以及可以运行 `codesign`、`hdiutil` 和挂载 APFS 文件镜像的环境。实测 Python 3.12，保持 Python 断言开启。先安装 `brew install dtc zstd`。确保默认 `python3` 满足版本要求。如果在 Debian x64 运行，可做源码检查、下载、导入（需系统安装 7zz）、容量和系统盘检查。镜像阶段需要上述 Mac 环境。

在新的空父目录执行，使用无空格路径。主仓库需要完整历史，不能直接下载 GitHub 源码 ZIP 或浅克隆。下列命令只在电脑上处理文件。

```bash
set -euo pipefail
umask 077
git clone --single-branch --branch main https://github.com/MrCashmere/Y700-macOS.git latest
cd latest
git rev-parse HEAD
python3 -B -c 'import sys; assert sys.version_info >= (3, 11) and __debug__'
python3 -B y700_build/test_build.py
python3 -B -u y700_build/pipeline.py fetch
python3 -B -u y700_build/pipeline.py import --source /path/to/local-inputs --offline
python3 -B y700_build/pipeline.py check
python3 -B -u y700_build/pipeline.py all --offline
```

- `fetch` 先按 [CI 输入清单](../y700_ci/baseline.toml)准备同级的 `chenyuhao0628-legion-y700`，核验 elden 提交与各输入摘要。已有目录不会被切换版本或覆盖。要使用另一份已准备的检出，可将 `Y700_ELDEN_SOURCE` 设为它的绝对路径。指定的本地目录缺失或 `--offline` 缺件时会报错。E、I 及历史回读不额外拉取该来源。
- `fetch` 按[下载清单](fetch.py)核对 v0.14.0 和 v0.15.0 的 Git 提交，下载固定的编译对象、用户态组件、LLVM 18.1.8、7zz、Unicorn 和 Apple 锁文件指定的内核片段。下载后检查 SHA-256。失败时保留已有缓存，单独处理报错的文件。Mac 导入使用已校验的 7zz。
- 固定 v0.15 的大归档先请求 4 MiB。仅在服务器准确报告分段位置和总长后并发读取其余分段，最多八个连接。服务器若直接返回完整文件，也按固定长度和整件 SHA-256 核对。失败后临时片段不留作续传，已有的有效文件可离线复用。Apple 内核片段仍只按原偏移读取。
- `all` 依次运行 `check.sh`、重建 E、构建 I 对照组和组合组、运行主机模型、链接 TurnipMetal 以及独立回读。可改为依次执行 `e`、`i`、`tm`，每次均可带 `--offline`。`tm` 包含回读。不要重复执行已生成输出的阶段。
- 公开测试可单独运行 `bash check.sh`。完成 `fetch` 后在 Mac 上运行 `python3 -B y700_build/pipeline.py host` 可检查图形模型。Linux 上出现 ARM 汇编错误或进程被终止时，请保留失败记录，不能按通过计。
- 工具在仓库上一级生成 `cache/`、`inputs/`、`work/`、`bin/`、`peripheral-build/` 等目录。源码树内的 `y700_usb3/stock_phy.inc` 已由 Git 忽略。重新构建时选择新的空父目录，不要清理其他项目的同名目录。

### 如何确认重建结果

| 阶段 | 检查 |
| --- | --- |
| E | 从 Git 历史的 `e1020c3`、`b938cc8`、`91302ea` 和 v0.14.0 对象还原驱动。重新链接的内核 SHA-256 必须为 `80216e05e1360dead2aa896c4c300987b4eb428ffa38a4eeabdd517585cd3df7`。中间容器保留 v4 桌面，只供重建使用。 |
| I | 再次逐字节比对 E。v0.17.1 组合内核 SHA-256 必须为 `7b67805a0184686af00a1a73823a46c04cdcfad4054321df2d9bef33650fa09a`。回读 Project、代码签名、系统层、USB、触控和传感器，记录至 `../peripheral-build/i/verified-i.json`。 |
| TurnipMetal 03 | 重读并核对本次 I 构建的实际文件，替换图形和视频对象，接入 CPU 与显示带宽申报，核对设备树、内核、Data、DP 及外设。最后应输出 `PASS BOOT.BIN`。不同提交和 APFS 元数据会改变完整文件摘要。 |

```bash
python3 -B -u y700_build/pipeline.py verify --offline
(cd ../turnip-build/TB322FC-TurnipMetal-03 && shasum -a 256 -c SHA256SUMS)
```

`EFI/DARWIN/BOOT.BIN` 是 ESP 内的文件。不要直接写到 Android 的 boot 分区。旧版 `lab.py` 默认仍使用历史 I 文件摘要，重建流程自动启用 `--rebuilt-i` 并重新做内容校验。不要编辑核验记录来接受其他构建。

### 重建 I 的独立终端

`pipeline.py` 只为它启动的子进程设置工具链环境。在重建 I 后另开终端复验 [外设试链接](../y700_turnipmetal/PORTS.md#本地复验) 或 PowerKit 时，先进入仓库根目录。确保此时的 `python3` 是已安装的 Python 3.11+，再把重建生成的 `../bin` 加到路径前面。若板级检出在其他位置，沿用预取时的 `Y700_ELDEN_SOURCE`。

```sh
Y700_HOST_PYTHON="$(python3 -B -c 'import sys; assert sys.version_info >= (3,11) and __debug__; print(sys.executable)')"
export Y700_HOST_PYTHON
export Y700_LLVM="$PWD/../llvm18"
export Y700_UNICORN_PYTHON=/usr/bin/python3
export PYTHONPATH="$PWD/../peripheral-build/i/host-deps"
export Y700_ACF="$PWD/../stock.acf" Y700_ACDB="$PWD/../stock.acdb"
export DYLD_FALLBACK_LIBRARY_PATH=/usr/lib
export PATH="$PWD/../bin:$PATH"
```

若第一条命令报错，先选择合适的 Python，再继续。需要[虚拟机版 Unicorn](../y700_powerkit/host/README.md)时，在上面的步骤之后设置它的两个库路径。

默认 `tm` 和 `all` 构建 03 基础版。若要在本次重建的 I 上另做 PowerKit 05 四档，完成上述准备后执行以下命令。历史 I 使用另一套摘要及工具链，直接按 [PowerKit 说明](../y700_powerkit/README.md#源码构建)运行。

```sh
profiles=../turnip-build/TB322FC-TM03-PowerKit-05
python3 -Bu y700_turnipmetal/lab.py --tm03 --rebuilt-i --powerkit all --boot "$profiles"
python3 -Bu y700_turnipmetal/lab.py --tm03 --rebuilt-i --powerkit all --verify "$profiles"
(cd "$profiles" && shasum -a 256 -c SHA256SUMS)
```

## 原厂首装检查

[full.py](full.py) 只检查本地文件并整理输入，不连接平板。以 4 KiB 扇区计算 1 GiB ESP、8 MiB 空白 NVRAM 和完整系统盘的空间。当前 v4 Data 种子固定为 208,718,004,224 字节，约 194.38 GiB，容量更大的机器仍采用相同系统盘。余量只作空间预算。工具不调整分区，也不读取 Android 用户数据。

| 参数 | 离线输入 |
| --- | --- |
| `--gpt DIR` | 每种存储容量各指定一次。提供原厂状态的 `primary0.bin`、`secondary0.bin`、`primary4.bin`、`secondary4.bin`。每个主表 6 块、备表 5 块。校验主备 CRC、位置、分区类型、名称、边界和容量。不使用厂包中未展开的 GPT 模板。 |
| `--disk DIR` | 本机有权使用的 v4 完整系统盘。仅取固定摘要的 `layout.json`、`pages.bin`、全零 `macos_nvram.bin` 和 `macos_seg_000.bin` 至 `macos_seg_027.bin`。按段核对哈希、页数、位图覆盖及启动种子。 |
| `--stock DIR` | 对应原厂维护文件 `xbl_s_devprg_ns.melf`。文件哈希只能识别版本，不能证明 9008 会话可用。 |
| `--board DIR` | `12/` 和 `16/` 各需匹配 TB322FC 的 `live.dtb`、独立引导 `boot.img`、`stage0.bin`、`uefi-esp.img`、`UniXNU.efi`。校验 DDR、独立引导结构、Stage 0 和 UEFI 匹配关系及 EFI 类型。不要复用旧包启动链或其他机型的引导。 |

```bash
python3 -B y700_build/full.py matrix
python3 -B y700_build/full.py matrix --gpt /path/to/gpt/512
python3 -B y700_build/full.py audit --disk /path/to/system --stock /path/to/stock --gpt /path/to/gpt/512
```

仅有一份原厂表时，另外两种容量显示 `model`。同一容量的两行仅共用存储几何，内存适配需要另外验证。缺件会列出 `MISSING` 并返回 2。没有样本时可以省略对应参数。已提供但内容错误的输入会直接失败。

资料齐全时，以下命令在本机生成首装输入归档。归档使用 ZIP64，输出位置要支持大文件和硬链接。程序复跑 TurnipMetal 校验、写入系统盘头和摘要清单，再从 ZIP 逐项回读。打包排除原始 GPT、live DTB、persist 和设备身份文件。

```bash
python3 -B y700_build/full.py pack \
  --gpt /path/to/gpt/256 --gpt /path/to/gpt/512 --gpt /path/to/gpt/1024 \
  --disk /path/to/system --stock /path/to/stock --board /path/to/board \
  --output ../TB322FC-stock-install-inputs.zip
```

此处仅检查外部提供的引导文件，不能从名称或格式判断它们是否支持 TB322FC。请使用无设备身份信息的本机构建产物。仓库原有的 `build_y700_boot.sh` 还依赖板级 DTB、固件配置和本地 BootShim，不能单独交付两档内存的首装引导。

**该归档不能直接刷机。** 仍需在目标设备上核实已解锁状态、板型与实际分区，完成独立引导试启动、每机身份初始化、分区与 ESP 安装流程、9008 工具接入、断电恢复和回读验收。本仓库没有已验证的 TB322FC 全量写入流程。16 GB / 512 GB 设备此前的升级启动结果不能代替原厂首装测试。

## I 组合内核的版本边界

[当前 I 构建](pipeline.py#L100)在全新目录编译相机并运行审计。若手工复用历史 I 的 BOOT 与 Project，先按[相机重编步骤](../README.md#4-构建-turnipmetal-03-候选文件)准备当前提交的对象，再试链接。旧相机对象无法满足下述组合内核摘要。

在 `e43bd75` 和 `8b77523` 的源码上复建的 I v0.15.0 全量摘要为 `acbf044dacb6f382d16a43cca3e2f46958aff41c5dd5951c5b81b623e6a19ec6`。该版本可从历史提交单独复验。当前构建只接受表中的 v0.17.1 摘要。

v0.17.0 的组合内核摘要为 `2d4abc5d76be87abcaad35aaa8d0ea4634b11ca7b1309c2b1131a3efcccfcfa2`。在同一 E 基线上，v0.17.1 的两次独立链接结果完全一致。相比 v0.17.0，仅有 136 个 prelink 元数据字节和 29 个 kmod_info 版本字节不同。TM03 的内屏修复在组合内核通过检查后才加入，不能用旧组合内核代替。

在相同 E 内核上对比 `8b77523` 与 `28ab1f2`，197 个实际链接的输入对象中，代码变化限于 NativeUfs、相机、DP Bridge 和音频四个对象。其余模块的指令差异均能归到链接重定位，导入、导出和对象所属模块不变。对同一组对象只切换本地版号，差异为 136 个 prelink 元数据字节和 29 个 kmod_info 版本字节。0.17.0 的两次隔离试链接逐字节一致，在 `0ca70ce` 所对应的源码树再次复现。

以上对照止于主机试链接。工厂 E 容器、I 的 Project、应用签名、存储布局、传感器及回读收据仍有各自的完整校验，不能凭组合内核摘要推断通过。未改变上游 GPU/编译器输入或 26C62 系统锁。
