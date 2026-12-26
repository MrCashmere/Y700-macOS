<!-- SPDX-License-Identifier: LicenseRef-MITNC-1.1 -->
# UniToolKit · TB322FC 传感器参数采集与打包工具

**UniToolKit v0.15.0** 适用于联想拯救者 Y700 第四代（TB322FC / SM8750）。可在 Windows、macOS 或 Linux 上采集本机传感器参数，并用已有的 TurnipMetal 候选生成 OTA 包或首装材料。

**只含源码与脚本。** 发布归档不包含 Apple 系统镜像、联想/高通固件、本机传感器参数或任何构建产物；这些内容只在本机生成和使用，请遵守随附的 `NOTICE` 与仓库中 `y700_build/README.md` 的分发限制。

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

需要 Python 3.11+，仅用标准库。版本命令应输出 `UniToolKit 0.15.0`。需要重新打包工具本身时见[发布归档](#4-打包-unitoolkit-发布归档)。

校验归档（macOS / Linux / Windows 任选其一）：

```sh
shasum -a 256 -c SHA256SUMS        # macOS
sha256sum -c SHA256SUMS            # Linux
```

Windows PowerShell：`Get-FileHash UniToolKit-*.zip -Algorithm SHA256`，与 `.zip.sha256` 中的摘要比对。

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

生成的清单分别记录工具版本 `toolkit_version` 和候选标签 `version`。两者默认都是 0.15.0。打包旧系统时请用 `--version 0.14.9` 标明实际版本。打包不会修改 BOOT.BIN、升级驱动或将基础版变成可机内更新的 PowerKit 版本。

以下命令在仓库根目录执行（`PYTHONPATH=UniToolKit` 让 `python3 -m unitoolkit` 找到模块）；在解压的发布归档里可改为进入 `UniToolKit/` 目录后直接运行 `python3 -m unitoolkit`。Windows PowerShell 下把 `PYTHONPATH=UniToolKit python3 -B` 换成 `$env:PYTHONPATH='UniToolKit'; py -3 -B`（或进入 `UniToolKit` 目录运行 `py -3 -B -m unitoolkit`）。`CANDIDATE` 是构建输出目录（含 `EFI/DARWIN/BOOT.BIN`、`EFI/DARWIN/erhai-sensors.pack`、可选 `boot-args.txt` 与 `SHA256SUMS`），例如 `../turnip-build/TB322FC-TurnipMetal-03` 或 `../turnip-build/TB322FC-TM03-PowerKit-05/safe`。

### OTA 更新包

```sh
CANDIDATE=../turnip-build/TB322FC-TurnipMetal-03
PYTHONPATH=UniToolKit python3 -B -m unitoolkit pack ota \
  --candidate "$CANDIDATE" \
  --out ../TB322FC-TurnipMetal-03-OTA.zip
```

`--sensors` 可用 `sensors` 命令的输出目录或 `erhai-sensors.pack` 替换候选目录里的传感器包。工具会自动寻找候选目录或上一级 `tools/y700-ota` 一并打包。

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

**从0刷会重新分区并清空数据。** 按仓库文档，原厂首装仍需在目标机核实解锁状态、底包与分区表，完成独立引导试启动与 9008 写入验收；`manifest.json` 如实记录 `directly_flashable`，本包不是可直接交给 9008 工具盲目刷入的通用安装包。详见 [y700_build/README.md](../y700_build/README.md)。

### 一次生成两种包

```sh
PYTHONPATH=UniToolKit python3 -B -m unitoolkit pack all \
  --candidate "$CANDIDATE" \
  --inputs ../TB322FC-stock-install-inputs.zip \
  --out-dir ../dist
```

## 4. 打包 UniToolKit 发布归档

在仓库根目录运行，目标目录须为新目录或空目录。省略版本参数时使用 `UniToolKit/VERSION`。

```sh
PYTHONPATH=UniToolKit python3 -B -m unitoolkit release --out ../release-unitoolkit/0.15.0
```

在任意 Windows / macOS / Linux 机器本地运行。输出 `UniToolKit-<版本>.zip`、`UniToolKit-<版本>.zip.sha256`、`SHA256SUMS` 与 `RELEASE_NOTES.md`。归档内是 `UniToolKit/` 自包含源码（含本测试文件与 `SHA256SUMS`），解压即可使用，不依赖 GitHub 或网络。

仓库另提供 Linux（`ubuntu-latest`）的 GitHub Actions 流程 [.github/workflows/release.yml](../.github/workflows/release.yml)：在 GitHub Release 发布时自动运行本测试、构建 `UniToolKit-<tag>.zip` 并上传到该 Release；`workflow_dispatch` 只上传为工作流制品。本地运行仍是默认路径，Action 流程仅作附加。

## 离线测试

```sh
python3 -B UniToolKit/test_unitoolkit.py
```

测试不连接任何设备：用纯 Python 构造最小 ext4 `persist` 镜像与 GPT，用假 `adb` / `fastboot` / `qdl` 脚本覆盖 ADB、Fastboot→9008→qdl 两条采集链路，并覆盖打包、校验、拒绝路径与发布归档。测试在 POSIX 上使用可执行脚本（Windows 上自动改用 `.cmd` 包装）；仓库 `check.sh` 与 `y700_ci` 的 gates 组也会运行它。

## 来源与许可

SSCPACK1 格式与 ext4 解析规则来自本仓库既有实现：[make-erhai-sensor-pack.py](../y700-macos/drivers/soc/sensors/make-erhai-sensor-pack.py)（BSD-2-Clause-Patent，UniXNU contributors 与 Leo Zhang）和 [make_y700_sensor_pack.py](../y700_sdhc/make_y700_sensor_pack.py)（BSD-2-Clause-Patent）。UniToolKit 新增代码使用 [MITNC 1.1](../LICENSES/LicenseRef-MITNC-1.1.txt)（MIT + No Capture License，源码可见许可）；发布归档随附该许可全文。
