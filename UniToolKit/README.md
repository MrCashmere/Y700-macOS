<!-- SPDX-License-Identifier: LicenseRef-MITNC-1.1 -->
# UniToolKit · TB322FC 传感器参数采集与打包工具

**UniToolKit v0.17.2** 适用于联想拯救者 Y700 第四代（TB322FC / SM8750）。工具提供 Windows、macOS 和 Linux 的本地采集与归档入口。源码归档提供主机离线核验与只读候选报告；设备操作属于独立的机型匹配、授权输入、完整备份和确认流程。请勿依据预检结果直接安装。

**只含源码与脚本。** 发布归档不包含 Apple 系统镜像、联想/高通固件、本机传感器参数或任何构建产物；这些内容只在本机生成和使用，请遵守随附的 `NOTICE` 与仓库中 `y700_build/README.md` 的分发限制。

**内屏启动修复随 Y700 v0.17.1 仓库源码提供。** 若 v0.17.0 启动时在 120 → 165 Hz 切换处退出，请从同标签完整仓库重新构建 TM03。仅更新工具或重新打包已有 BOOT.BIN 不会改变显示驱动。两版均未开放机内 OTA 写入。

## 获取与运行

从仓库或解压后的目录进入 `UniToolKit/`。以下命令只显示版本和帮助。

```sh
# macOS / Linux
python3 -B -m unitoolkit --version
python3 -B -m unitoolkit --help

# Windows（PowerShell / CMD）
py -3 -B -m unitoolkit --version
py -3 -B -m unitoolkit --help
```

需要 Python 3.11+，仅用标准库。版本命令应输出 `UniToolKit 0.17.2`。需要重新打包工具本身时见[发布归档](#4-打包-unitoolkit-发布归档)。

### 区分默认源码、TM110/TM120 与历史打包版本（只读）

工具自身版本为 **0.17.2**；只读 `candidate-status` 默认显示 **TM100 1.0.1 实验性源码候选**，显式 `--version 0.17.1` 显示历史候选。既有打包匹配与候选预检仍为 **0.17.1 / TM03**。
支持显式查询 **1.1.0 / TM110** 和 **1.2.0 / TM120** 的独立源码状态，不更改默认源码或既有打包版本。可运行：

```sh
python3 -B -m unitoolkit candidate-status --version 1.1.0 --json
python3 -B -m unitoolkit candidate-status --version 1.2.0 --json
```

这会返回 `candidate_kind=partial-experimental-source`、`integration_status=partial`、`installable_package=false`。命令只说明分支范围，不运行测试，也不读取设备。TM110/TM120 不接受 `--display-report`：1.0.x 的测试记录不能为本分支背书。实际主机回放见 [TM110](https://github.com/MrCashmere/Y700-macOS/blob/main/y700_turnipmetal/v110/README.md) 与 [TM120](https://github.com/MrCashmere/Y700-macOS/blob/main/y700_turnipmetal/v120/evidence/integrated-20261231/REPORT.zh-CN.md)。

**先看手里的工具来自哪里。** [已发布的 v0.17.1 ZIP](https://github.com/MrCashmere/Y700-macOS/releases/tag/v0.17.1)（提交 `7fd1e81`）没有 `candidate-status`。主线提交 `f80aa81` 已含该命令，但当时仍自报 0.17.1。此分支的工具改报 **0.17.2**，包名与旧版不同；旧归档不替换、不改名。

```sh
python3 -B -m unitoolkit candidate-status
python3 -B -m unitoolkit candidate-status --json
python3 -B -m unitoolkit candidate-status --version 0.17.1 --json
python3 -B -m unitoolkit candidate-status --version 1.0.1 \
  --display-report /path/to/display-verification.json --expected-sha256 "$REPORT_SHA256"
```

JSON 中 `default_source_version` / `default_source_graphics` 表示默认源码（1.0.1 / TM100），`selected_source_version` / `selected_source_graphics` 表示本次查询，`default_package_version` / `default_package_graphics` 表示仍保留的历史打包匹配（0.17.1 / TurnipMetal 03）；旧字段 `default_graphics` 保留为打包图形栈兼容别名。

最后一条命令只读取从可信源码运行 `lab.py --tm100 ... --display-out` 所产生的
`display-verification.json`，摘要需从可信的独立记录取得。核对 panel、DP、cursor、
color、bands、blank-wake 六组成功退出且无 sanitizer 报告。旧版五组报告需指定
`--version 1.0.0`，两种报告不能混用。另保留
`panel-frame-personalities` 的 Apple SDK/框架运行时阻塞状态；不认识的字段、
缺组、失败、摘要不符或不合理用时均停止。报告内容与摘要一致不代表测试过程、
源码出处或真机结果已独立验证。没有提供报告时仅显示版本状态。
`--json` 供本地工具读取，明确标记目标运行和安装未验证。
旧版工具归档继续使用原有的版本、摘要及清单核验。参见
[TM100 证据和范围](https://github.com/MrCashmere/Y700-macOS/tree/main/y700_turnipmetal/v100)。

### 离线核验下载的工具

在执行下载的代码之前，先从可信发布记录独立取得 ZIP 的 SHA-256。将 ZIP、同名 `.zip.sha256` 和外部 `SHA256SUMS` 放在同一目录。从已有的可信仓库根目录运行下列命令，`EXPECTED_SHA256` 是独立取得的 64 位十六进制摘要。

```sh
PYTHONPATH=UniToolKit python3 -B -m unitoolkit verify-release \
  ../release-unitoolkit/0.17.2/UniToolKit-0.17.2.zip --expected-sha256 "$EXPECTED_SHA256"
```

该命令只读本地文件，先比对整包摘要和两个外部校验文件，再核对 ZIP 内的文件名、普通文件权限、版本及两层 `SHA256SUMS`。不会联网、解压或执行包内程序。核验历史归档时显式传 `--version 0.17.1`、`--version 0.17.0` 或 `--version 0.15.0`，旧版文件名和包内版本都带 `v` 时传 `--version v0.15.0`。任一项不符即停止。随包摘要只能帮助发现损坏，不能独立证明来源。

也可在下载目录、解压根目录和解压后的 `UniToolKit/` 分别复核对应清单。

```sh
shasum -a 256 -c SHA256SUMS        # macOS
sha256sum -c SHA256SUMS            # Linux
```

Windows PowerShell：`Get-FileHash UniToolKit-*.zip -Algorithm SHA256`，与独立取得的摘要及 `.zip.sha256` 比对。

可选外部工具（按本机 PATH 查找，也可用 `--adb` / `--fastboot` / `--qdl` / `--sevenz` 指定完整路径；Windows 下为 `adb.exe`、`fastboot.exe`、`qdl.exe`、`7z.exe` 等）：

| 工具 | 用途 |
| --- | --- |
| `adb` | ADB 方式读取设备上的传感器参数 |
| `fastboot` | 把 Fastboot 设备自动切到 9008（`fastboot oem edl`） |
| `qdl`（v2.9+） | 9008 方式读取 `persist` 分区（`qdl ... read <地址> <文件>`） |
| `7zz` / `7z` | 从 `vendor.img` / `super_7.img` 解出 `vendor/etc/sensors` |
| 原厂 Firehose 维护程序 | 9008 读取所需，例如原厂 `xbl_s_devprg_ns.melf`（用 `--programmer` 指定） |

## 1. 检测已连接设备

```sh
python3 -m unitoolkit detect
```

同时探测 ADB（`adb devices -l`）、Fastboot（`fastboot devices`）和 Qualcomm 9008（USB `05c6:9008`；macOS 用 `ioreg`，Linux 用 sysfs，Windows 用 PnP 串口）。有可用设备时返回 0，否则返回 1。

## 2. 自动获取传感器参数

```sh
python3 -m unitoolkit sensors --out /path/to/new-private-dir
```

`--via auto`（默认）按当前连接状态自动选择路径：

### ADB 方式（`--via adb`）

设备已启动 Android 且 `adb` 可见时使用。工具读取：

- `/vendor/etc/sensors`（`sns_reg_config`、`config/*.json` 等原厂配置）
- `/mnt/vendor/persist/sensors/registry`（本机传感器注册表与校准参数；需要 root 或 `su`）
- `/sys/devices/soc0/{hw_platform,platform_subtype,platform_subtype_id,platform_version,soc_id,revision}`

读取后校验 `soc_id == 618`（SM8750）、必需配置文件和注册表条目数，生成 `erhai-sensors.pack`。没有 root 时工具会明确报错，不会产出不完整的包。

### Fastboot 自动进 9008 方式（`--via fastboot`）

设备处于 Fastboot 时使用。工具先执行 `fastboot oem edl`（失败时回退 `fastboot reboot edl`），等待设备枚举为 Qualcomm 9008，然后通过 `qdl` 读取 LUN0 的 `persist` 分区：

1. 先读 LUN0 前 6 个扇区解析 GPT，定位 `persist` 的起始扇区与长度；
2. 用 `qdl -s ufs <programmer> read 0/<start>+<count> persist.img` 读出分区（GPT 解析失败时回退按分区名 `0/persist`）；
3. 只读解析 ext4 镜像里的 `sensors/registry`，绝不挂载镜像。

9008 只能读到 `persist`，所以还需要本机 `vendor/etc/sensors` 配置，二选一：

```sh
# 已解出 vendor 配置目录（包含 sns_reg_config 与 config/）
python3 -m unitoolkit sensors --via fastboot \
  --programmer /path/to/xbl_s_devprg_ns.melf \
  --vendor /path/to/vendor/etc/sensors \
  --out /path/to/new-private-dir

# 或者直接从本地 vendor.img / super_7.img 解出（需要 7zz/7z）
python3 -m unitoolkit sensors --via fastboot \
  --programmer /path/to/xbl_s_devprg_ns.melf \
  --vendor-image /path/to/vendor.img \
  --out /path/to/new-private-dir
```

`--via edl` 适用于设备已经在 9008 模式的情况。`--reset` 会在读取完成后尝试 `qdl reset` 让设备离开 9008；`--keep-persist` 会把读到的 `persist.img` 保留在输出目录（默认删除，因为它是设备私有数据）。

`--programmer` 也可用环境变量 `UNITOOLKIT_FIREHOSE` 指定；未指定时会按 `stock/images/xbl_s_devprg_ns.melf`、`Tools/prog_firehose_tb322fc.melf` 等常见位置查找。

### 输出目录（私有，权限 0600）

```
manifest.json                     # 采集方式、设备信息、文件摘要、pack 摘要
erhai-sensors.pack                # SSCPACK1 传感器包
vendor/etc/sensors/...            # vendor 配置
persist/sensors/registry/...      # persist 注册表（相对路径）
soc0/<attribute>                  # soc0 属性
persist.img                       # 仅 --keep-persist 时保留
```

`manifest.json` 记录 `acquired_via`（`adb` / `fastboot-edl` / `edl`）、`registry_source`（`adb` / `persist-ext4`）、`vendor_source`（`device` / `directory` / `image`）、`soc0_source`（`device` / `known-tb322fc`）以及每个文件的 SHA-256。**输出含本机校准参数，请勿上传或用于其他设备。**

## 3. 自动打包

清单中的 `toolkit_version` 为 0.17.2。`pack ota`、`pack full` 和 `pack all` 默认要求候选版本为 0.17.1，而不是工具版本。**历史候选必须显式传入匹配的 `--version 0.17.0`、`--version 0.15.0` 或 `--version 0.14.9`**。参数可带 `v` 前缀和 `-test` 后缀，清单的 `version` 保留匹配的标签。缺省时发现旧输入或显式版本不符都会停止。打包不会修改 BOOT.BIN、升级驱动或改变固定上游依赖与 26C62 基线。

以下命令在仓库根目录执行（`PYTHONPATH=UniToolKit` 让 `python3 -m unitoolkit` 找到模块）；在解压的发布归档里可改为进入 `UniToolKit/` 目录后直接运行 `python3 -m unitoolkit`。Windows PowerShell 下把 `PYTHONPATH=UniToolKit python3 -B` 换成 `$env:PYTHONPATH='UniToolKit'; py -3 -B`（或进入 `UniToolKit` 目录运行 `py -3 -B -m unitoolkit`）。`CANDIDATE` 是构建输出目录（含 `EFI/DARWIN/BOOT.BIN`、`EFI/DARWIN/erhai-sensors.pack`、必需的 `SHA256SUMS` 与可选 `boot-args.txt`），例如 `../turnip-build/TB322FC-TurnipMetal-03` 或 `../turnip-build/TB322FC-TM03-PowerKit-05/safe`。

### 只读检查候选

从可信构建记录取得 BOOT.BIN 的独立 SHA-256，设为 `BOOT_SHA256`。以下命令默认期望 0.17.1。核对历史候选时加 `--version 0.17.0`、`--version 0.15.0` 或 `--version 0.14.9`。

```sh
PYTHONPATH=UniToolKit python3 -B -m unitoolkit verify-candidate \
  --candidate "$CANDIDATE" --expected-sha256 "$BOOT_SHA256"
```

此命令只做 **KC/DT 版本与输入预检**。它检查 DarwinBoot 四段长度、设备树版本、本地驱动与依赖版本，拒绝在内核集合中找不到的本地依赖，并核对 BOOT.BIN 和传感器包的清单摘要。SSCPACK1 文件总长最多 4 MiB，包含头部、条目表、名称区和数据。文件与目录按路径字节严格递增，目录的偏移与长度均须为零。

预检不生成包，不能证明完整镜像通过验证。驱动身份与依赖拓扑、启动参数和设备状态须独立验收。Project 内的 App 与签名由仓库原有 APFS 回读流程核验。

### OTA 候选材料

```sh
CANDIDATE=../turnip-build/TB322FC-TurnipMetal-03
PYTHONPATH=UniToolKit python3 -B -m unitoolkit pack ota \
  --candidate "$CANDIDATE" \
  --out ../TB322FC-TurnipMetal-03-OTA.zip
```

`--sensors` 可用 `sensors` 命令的输出目录或 `erhai-sensors.pack` 替换候选目录里的传感器包。若指定的文件与原文件指向同一文件（含硬链接），仍核对候选清单摘要。工具会自动寻找候选目录或上一级 `tools/y700-ota` 一并打包。

包内容：`EFI/DARWIN/BOOT.BIN`、`EFI/DARWIN/erhai-sensors.pack`、`boot-args.txt`、`tools/y700-ota`（可选）、`README.md`、`SHA256SUMS`、`manifest.json`。打包前校验 DarwinBoot 头部四段长度、SSCPACK1 传感器包结构与 `SHA256SUMS` 一致性；写入后逐文件回读。

### 从0刷全量包（首装材料）

```sh
# 用已有的首装输入归档（y700_build/full.py pack 产物）
PYTHONPATH=UniToolKit python3 -B -m unitoolkit pack full \
  --candidate "$CANDIDATE" \
  --inputs ../TB322FC-stock-install-inputs.zip \
  --out ../TB322FC-TurnipMetal-03-full.zip

# 或在仓库检出中，让工具调用 y700_build/full.py pack 现场生成输入归档
PYTHONPATH=UniToolKit python3 -B -m unitoolkit pack full \
  --candidate "$CANDIDATE" \
  --gpt /path/to/gpt/256 --gpt /path/to/gpt/512 --gpt /path/to/gpt/1024 \
  --disk /path/to/system --stock /path/to/stock --board /path/to/board \
  --out ../TB322FC-TurnipMetal-03-full.zip
```

包内容：`EFI/DARWIN/BOOT.BIN`、`EFI/DARWIN/erhai-sensors.pack`、`boot-args.txt`、`stock-install/...`（首装输入归档，逐项校验 `manifest.json` 里的 `sha256` 清单）、`README.md`、`SHA256SUMS`、`manifest.json`（`kind: full-from-zero`）。

对照 `y700_build/full.py` 的 TB322FC 清单，工具检查 `requires_unlocked_bl=true`、`device_writes=false` 和 `directly_flashable=false`。这些字段不能证明设备已经解锁。归档中的共享 BOOT.BIN 必须与候选同版。拒绝清单重复字段、重复路径、越界路径和符号链接。`pack all` 在生成两种包之前核对共享版本，`--prefix` 仅接受文件名前缀。

**从零安装会重新分区并清空数据。** 原厂首装仍需在目标机核实解锁状态、底包与分区表，完成独立引导试启动与 9008 写入验收。请遵守 `manifest.json` 中的 `directly_flashable=false`，勿把归档交给 9008 工具直接刷入。详见 [y700_build/README.md](https://github.com/MrCashmere/Y700-macOS/blob/v0.17.1/y700_build/README.md)。

### 一次生成两种包

```sh
PYTHONPATH=UniToolKit python3 -B -m unitoolkit pack all \
  --candidate "$CANDIDATE" \
  --inputs ../TB322FC-stock-install-inputs.zip \
  --out-dir ../dist
```

## 4. 打包 UniToolKit 发布归档

在仓库根目录运行，目标目录须为新目录或空目录。仓库根 `VERSION` 是项目源码版本 1.0.1，`CANDIDATE_VERSION` 是默认系统候选 0.17.1，`UniToolKit/VERSION` 必须是工具源码版本 0.17.2。`--version` 和 `--tag` 仅用于核对，均仅允许工具标签 `0.17.2` 或 `v0.17.2`；不能将工具重标成 1.0.1。文件名和包内版本均为 `0.17.2`。

```sh
PYTHONPATH=UniToolKit python3 -B -m unitoolkit release --out ../release-unitoolkit/0.17.2
```

本地运行后输出 `UniToolKit-<版本>.zip`、`UniToolKit-<版本>.zip.sha256`、`SHA256SUMS` 与 `RELEASE_NOTES.md`。归档内是 `UniToolKit/` 自包含源码（含本测试文件与 `SHA256SUMS`），含随附许可与 NOTICE。发布命令在返回成功前执行上述离线核验。解压后可在 `UniToolKit/` 中重打包，程序会先核对随附清单。源码 ZIP 不需要 Git、提交记录或网络。

这里只说明本地工具归档。本轮没有提交 GitHub Release，也没有改变历史发布工作流；不能将项目源码版本作为工具标签传入。

## 离线测试

从仓库根目录运行源码测试。第二条命令检查指定目录中的四个交付文件，须使用对应的 Git 提交和相同的打包环境。

```sh
python3 -B UniToolKit/test_unitoolkit.py
python3 -B y700_ci/test_toolkit_archive.py ../release-unitoolkit/0.17.2
```

同一提交中的 `y700_ci/test_toolkit_archive.py` 从当前提交独立构建，逐字节比对 ZIP、两份外部校验文件和发布说明。核对包内每个源文件之后，它在临时目录中加入仓库的两份参考程序，运行解压后的测试，再用解压出的源码重建归档。缺少参考测试或出现跳过都会导致复验失败。

只有 ZIP 时，可以在解压根目录执行第一条命令。此时缺少仓库的两个参考程序，传感器生成器与 ext4 解析器的两项交叉核对会显示跳过。其余测试用合成数据和模拟的 `adb`、`fastboot`、`qdl` 检查采集、归档和拒绝路径，不连接设备。

## 来源与许可

SSCPACK1 格式与 ext4 解析规则来自本仓库既有实现：[make-erhai-sensor-pack.py](https://github.com/MrCashmere/Y700-macOS/blob/v0.17.1/y700-macos/drivers/soc/sensors/make-erhai-sensor-pack.py)（BSD-2-Clause-Patent，UniXNU contributors 与 Leo Zhang）和 [make_y700_sensor_pack.py](https://github.com/MrCashmere/Y700-macOS/blob/v0.17.1/y700_sdhc/make_y700_sensor_pack.py)（BSD-2-Clause-Patent）。UniToolKit 新增代码使用 [MITNC 1.1](https://github.com/MrCashmere/Y700-macOS/blob/v0.17.1/LICENSES/LicenseRef-MITNC-1.1.txt)（MIT + No Capture License，源码可见许可）。解压后可在本目录的 `LICENSES/LicenseRef-MITNC-1.1.txt` 和 `NOTICE` 离线查看许可与署名。
