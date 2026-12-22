# Y700 TB322FU 构建说明

本项目在上游 v0.14.0 的基础上适配 TB322FU。完整移植需要本地固件、匹配的 arm64e 对象和 macOS 构建输入。只想检查逻辑或构建键盘，可以跳过系统构建部分。

## 不连接平板即可运行的检查

在 Linux 或 WSL 中进入仓库根目录。准备 Python 3.11 或更新版本、Clang、GCC、G++、UBSan 运行库和 Bash。使用 Git 克隆仓库，保留可执行位与 LF 换行。构建工具会在源码目录运行 `git ls-files`，因此需要保留 .git。

```sh
bash check.sh
```

该脚本使用临时目录，检查 Y700 脚本语法、USB-C 控制器状态机、双显示管线、既有帧率记录和键盘布局。它不尝试访问串口或写入平板。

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

## 系统构建流程

使用隔离的 Linux 构建环境。当前脚本沿用开发机的 `/root/y700-*` 工作目录，需要可写权限。准备上游工具链、QEMU、设备树编译器、Docker、LLVM 工具和足够的本地空间。保留 Python 的断言检查，不能用 `python -O`。请勿在唯一的一份固件或构建目录上试验。补丁脚本会替换工作副本并使旧缓存失效。

1. [引导构建](build_y700_boot.sh) 检查设备树，按固件锁文件准备代码，在独立目录构建 UEFI 和 Stage 0，输出到 `out/boot/`。
2. [基础系统构建](build_y700_macos.py) 复用上游 v0.14.0 预编译对象和本机引导组件。需要自行设置环境变量 `Y700_MACOS_SECTORS`，值为当前 macOS 分区实际的 4096 字节扇区数量。只用于本地镜像大小计算。工作目录为 `/root/y700-build`。
3. 确认基础驱动对象已解包后，在工作副本上运行 [触摸与 ADSP 适配](patch_y700_touch.py) 和 [GPU 与蓝牙适配](patch_y700_gpu_bt.py)，再重新运行基础系统构建。检查对象版本、固件来源及缓存状态。遇到指令或哈希不匹配时停止，勿跳过校验。
4. `bash y700_dual/build.sh` 在 `/root/y700-combined` 生成含触摸及双 USB-C 适配的基线，执行 USB 模型和触摸坐标检查。
5. 准备好上述本地输入后，运行 `python3 -B y700_input/build_input.py --check`，检查音频、背光、显示和按键适配。去掉 `--check` 后生成最终本地文件 `y700_input/candidate/BOOT.BIN`。该入口依次复用 [音频与背光](y700_av/build.py)、[显示](y700_display/build_display.py) 和 [实体按键](y700_input/build_input.py) 的实现。

这些脚本依赖特定预编译对象和启动文件布局。已在具备上述本地输入的环境中验证最后的驱动重建和打包，未在一台空白机器上从零走完整个系统构建。源码版移除了依赖开发机具体文件簇的增量刷写流程。构建产物只在本地使用，请遵守 [上游分发说明](NOTICE)。

## 显示与性能

两条 VIG 管线各负责 952 × 3040 像素，共用 CTL0。原生尺寸下使用硬件垂直同步和多缓冲翻页，启动时检查图层布局、步幅和缓冲区。测试版保留了原来的背光关屏控制，未启用一加机型的面板断电重建。

[性能记录](y700_display/) 提供短时测试的原始统计。`measure.ps1` 仅适合已经开启 USB 调试 Shell 的测试机，运行前核对串口、图形用户与 UID。它会弹出临时移动窗口、短暂打开两项性能追踪并在采集结束后检查追踪状态。
