# Y700 TB322FU 构建说明（历史版本）

国行 **TB322FC** 请使用 [TurnipMetal 03 空目录重建](y700_build/README.md)、[03 离线验收](y700_turnipmetal/RECOVERY-03.md)、[PowerKit 05](y700_powerkit/README.md) 和[外设候选](y700_turnipmetal/PORTS.md)。[公开主机测试](y700_ci/README.md)不需要厂包和系统镜像。

本项目在上游 v0.14.0 的基础上适配 TB322FU。完整移植需要本地固件、匹配的 arm64e 对象和 macOS 构建输入。只想检查逻辑或构建键盘，可以跳过系统构建部分。

## 不连接平板即可运行的检查

在 Linux 或 WSL 中进入仓库根目录。准备 Python 3.11 或更新版本、Clang、GCC、G++、UBSan 运行库和 Bash。使用 Git 克隆仓库，保留可执行位与 LF 换行。构建工具会在源码目录运行 `git ls-files`，因此需要保留 .git。

```sh
bash check.sh
```

该脚本使用临时目录，检查 Y700 脚本语法、USB-C 控制器状态机、双显示管线、既有帧率记录、键盘布局及触摸分区。还会测试电源键策略、四档刷新时序、SD 卡参数解析、手电筒访问判断、空密码账号的锁定状态处理、菜单栏本地化和充电读数。它不尝试访问串口或写入平板。

横屏键盘需要额外的 `llvm-nm`、`llvm-objdump` 和 `ld64.lld-18`。可在同一环境中运行以下命令。

```sh
python3 Y700Keyboard/build.py
```

构建结果位于 `Y700Keyboard/Y700-Keyboard.zip`。安装、辅助功能授权和退出方法见 [键盘说明](Y700Keyboard/README.md)。

## 完整移植需要的本地输入

| 输入 | 用途 |
| --- | --- |
| 与此版本匹配的[上游 Git 仓库](https://github.com/yzddmr6/onepluspad-2pro-macos) | 恢复未分发的上游设备配置和固件。固定提交为 `190aa67ffd3069f0e4b33e0123f2e9b8c246e615` |
| `inputs/prebuilt/v0.14.0/`、`inputs/` 和 `inspect_prebuilt/boot/boot-inputs/esp-shim.bin` | 上游预构建归档、构建工具、本地合法取得的系统输入和引导组件 |
| `device_info/live.dtb` | 对照目标平板的内存分布，检查启动链 |
| `backups/touch_fw/novatek_ts_csot_3k_fw.bin` | 本机触控固件，由 `patch_y700_touch.py` 检查并处理 |
| `backups/gpu_fw/gen80000_zap.mbn` | 本机 GPU 固件，由 `patch_y700_gpu_bt.py` 处理 |
| `Y700_ACF`、`Y700_ACDB` | 本机音频配置文件的绝对路径，默认在 `/root/y700-av/` 下查找 `stock.acf` 和 `stock.acdb` |

测试音频配置取自 TB322FU_ZUXOS_1.1.11.120 的 vendor 分区，对应 `firmware/aw882xx_acf.bin` 和 `etc/acdbdata/sun_qrd_sku2/QRD_sun_sku2_acdb_cal.acdb`。构建代码会校验对应的摘要、器件型号和数据线选择。不要用其他机型的功放配置替代。

只在有权使用相应文件的前提下，从已有的上游本地仓库恢复未随本仓库发布的输入。脚本读取固定提交，保留已经存在的本机替换文件。仅需验证已准备好的驱动目录时，可以加 `--boot-only`，只恢复引导配置。

```sh
python3 prepare_vendor.py /path/to/onepluspad-2pro-macos
```

## 历史分区容量的边界

`store_pages` 先扣除一页头部，再为数据页计算位图。逻辑盘仍需至少 64 GiB。以 4096 字节扇区计，64 GiB 数据需要 16,777,216 页、512 页位图和 1 页头。只有 64 GiB 的物理空间不够。FC 固定种子与分区预算不变。

旧式分区恰好用尽最后一页位图且无富余页时，旧估算会少给 1 MiB。对于已经按较小逻辑容量准备的系统，请保留同一容量的原始材料。新上限不能证明旧盘可以改变尺寸，盘头、种子或布局不符时仍拒绝更新。

## 系统构建流程

使用隔离的 Linux 构建环境。当前脚本沿用开发机的 `/root/y700-*` 工作目录，需要可写权限。准备上游工具链、QEMU、设备树编译器、Docker、LLVM 工具和足够的本地空间。保留 Python 的断言检查，不能用 `python -O`。请勿在唯一的一份固件或构建目录上试验。补丁脚本会替换工作副本并使旧缓存失效。

1. [引导构建](build_y700_boot.sh) 检查设备树，按固件锁文件准备代码，在独立目录构建 UEFI 和 Stage 0，输出到 `out/boot/`。
2. [基础系统构建](build_y700_macos.py) 复用上游 v0.14.0 预编译对象和本机引导组件。需要自行设置环境变量 `Y700_MACOS_SECTORS`，值为当前 macOS 分区实际的 4096 字节扇区数量。只用于本地镜像大小计算。工作目录为 `/root/y700-build`。
3. 确认基础驱动对象已解包后，在工作副本上运行 [触摸与 ADSP 适配](patch_y700_touch.py) 和 [GPU 与蓝牙适配](patch_y700_gpu_bt.py)，再重新运行基础系统构建。检查对象版本、固件来源及缓存状态。遇到指令或哈希不匹配时停止，勿跳过校验。
4. `bash y700_dual/build.sh` 在 `/root/y700-combined` 生成含触摸及双 USB-C 适配的基线，执行 USB 模型和触摸坐标检查。
5. 准备好上述本地输入后，运行 `python3 -B y700_sdhc/build.py --check` 编译驱动并检查对象布局。更新过 USB 角色切换代码后，务必先重新执行第 4 步，以免复用旧对象。

## 组合构建

最后三个入口共用 [firmware.py](y700_status/firmware.py)。任选一个即可，无需按顺序生成前一版镜像。加 `--check` 时只检查驱动，跳过桌面程序及系统打包。完整构建另需匹配的 SDK、LLVM 18、ASan 运行库和基础构建产出的桌面卷、工具及程序。请把环境变量设到自己有权使用的本地 SDK 根目录。

| 入口 | 包含功能 |
| --- | --- |
| `y700_input/build_input.py` | 原有音频、背光、显示、触摸、双 USB 和音量键 |
| `y700_status/firmware.py` | 加入电源键、原生键盘、旋转服务和菜单栏应用 |
| `y700_refresh/build.py` | 再加入四档刷新率 |
| `y700_sdhc/build.py` | 全部功能，含 TF 卡、s2idle、小组件锁状态修复、双麦克风、手电筒和传感器 |

```sh
export Y700_DARWIN_HEADERS=/path/to/iPhoneOS16.5.xnu.sdk
export STATUS_SDK=/path/to/MacOSX26.5.sdk
export Y700_STAGE=/root/y700-port
python3 -B y700_sdhc/build.py
```

`Y700_STAGE` 是组合构建的临时目录。最终的 `BOOT.BIN` 在所选入口所在目录的 `candidate/` 下。该文件依赖匹配的系统卷和引导配置，不能作为整分区镜像写入。在本地从零制作系统时，账户模板仍默认要求非空密码。只有新镜像配方显式设置 `allow_empty_password = true` 和 `password = ""` 才会使用空密码。任何能接触设备的人都可以登录空密码账号，请勿在共享设备上这样设置。

这些脚本依赖特定预编译对象和启动文件布局。已在具备上述本地输入的环境中验证最后的驱动重建和打包，未在一台空白机器上从零走完整个系统构建。源码版移除了依赖开发机具体文件簇的增量刷写流程。构建产物只在本地使用，请遵守 [上游分发说明](NOTICE)。

## 传感器配置

组合构建会启用传感器和自动旋转。还需要从对应机型的 `vendor/etc/sensors` 和目标平板自己的 `persist` 分区备份生成配置。前者须包含 `sns_reg_config` 和完整的 `config/` 目录，后者须为原始 ext4 镜像。请在本地运行以下命令，并把路径替换为自己的文件位置。

```sh
python3 -B y700_sdhc/make_y700_sensor_pack.py \
  --vendor /path/to/vendor/etc/sensors \
  --persist /path/to/this-tablet/persist.img \
  --out /path/to/private/erhai-sensors.pack
```

工具只读解析备份里的传感器注册表，不挂载分区，遇到不支持的格式或已有的输出文件会停止。制作本机的 EFI 系统分区时，将生成文件放在 `EFI/DARWIN/erhai-sensors.pack`。单独替换 `BOOT.BIN` 不会同时安装这个文件。请勿公开备份和生成的配置，也不要将一台平板的校准文件复用到另一台。

## 显示与性能

两条 VIG 管线各负责 952 × 3040 像素，共用 CTL0。原生尺寸下使用硬件垂直同步和多缓冲翻页，启动时检查图层布局、步幅和缓冲区。[刷新率时序表](y700_refresh/refresh_table.h) 定义各档的面板与 DPU 参数。[cgmodes.c](y700_refresh/cgmodes.c) 可在 macOS 上枚举显示模式，不带参数时只查询。

[性能记录](y700_display/) 提供短时测试的原始统计。`measure.ps1` 仅适合已经开启 USB 调试 Shell 的测试机，运行前核对串口、图形用户与 UID。它会弹出临时移动窗口、短暂打开两项性能追踪并在采集结束后检查追踪状态。

## TB322FC / TurnipMetal 1.2 源码入口

默认**源码**选择为 TM120 1.2.0：`python3 -B y700_turnipmetal/lab.py` 仅显示提示；固定公开输入必须由调用者明确提供。[Y700 TM120](y700_turnipmetal/v120/README.zh-CN.md) 提供源码导出、500 轮主机编译与回归以及四专项入口；以 `--tm120` 显式选择等价。历史 [TM100](y700_turnipmetal/v100/README.md) 与 [TM110](y700_turnipmetal/v110/README.md) 分别指定 `--tm100` 和 `--tm110`。`--tm03`、既有 `--host-only` 回归和原有镜像制作/回读的参数仍走旧解析器；0.17.1 / 26C62 / TM03 的历史构建方式、生产配对及版本检查不变。TM120 命令只处理源码和主机测试。
