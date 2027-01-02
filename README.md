# macOS on Lenovo Legion Y700 Gen 4

联想拯救者 Y700 四代（elden / Snapdragon 8 Elite）国行 TB322FC 的 macOS 源码移植与主机测试项目。

主线源码与 UniToolKit 统一标识 **1.3.0**，系统候选保持独立版本：

| 组成 | 当前版本 | 用途 |
| --- | --- | --- |
| 主线源码 | [1.3.0 / TM130](y700_turnipmetal/v130/README.zh-CN.md) | 固定 S130/G130 源码导出、FC 适配与离线回归 |
| 历史源码入口 | [1.0.1 / TM100](y700_turnipmetal/v100/README.md)、[1.1.0 / TM110](y700_turnipmetal/v110/README.md)、[1.2.0 / TM120](y700_turnipmetal/v120/README.zh-CN.md) | 显式复验旧版本 |
| UniToolKit | [1.3.0](UniToolKit/README.md) | 本地只读候选查询、采集与归档工具源码 |

现有系统候选的匹配版本为 **0.17.1 / TM03 / 26C62**。源码和工具版本同步，不改变现有系统候选的匹配；TM130 保留 FC8 的既有默认配置与 WindowServer 1536 MiB 预算。

## 1.3.0 源码增量

上游系统与 GPU 用户态/内核态成对固定于 v1.3.0。FC 沿用本机型的输入、显存预算和硬件授权边界，不以其他平板的运行结果代替 Y700。源码选择、变更和复现命令见 [TM130 中文说明](y700_turnipmetal/v130/README.zh-CN.md)。

## 历史：1.2.0 源码增量

完成上游 S120/G120 源码配对和 FC 板级适配。以下数据来自可复现的 Linux 主机、软件 GPU 与生成驱动源代码的实际测试。

| 模块 | 实际源码工作与测试 |
| --- | --- |
| 编译器与 Mesa | 使用 LLVM 21.1.8、固定 Mesa 和 66 条补丁真实编译，271 项 G120 AIR/软件 Vulkan 测试通过。另有真实 FC 及上游源的 229 个独立原生场景。 |
| Bluetooth H4 | 控制器真实发送/应答/拒绝、UART park、TTY 关闭 RX 队列、扫描事务。217 场景、7,722 个断言，同一旧 FC 候选890个不符、修正后0个。 |
| Gunyah 源码契约 | FC 资源描述传递、来宾预算与资源回收的35项主机检查；独立锁定的 libkrun/EDK2 共8个补丁按原来源复放。 |
| Adreno GPU 源码 | 7 个真实 host 翻译单元、5 个交叉编译的 arm64e 未链接对象；真实 NativeAdrenoRing 在合成主机模型中执行18条轨迹与6038次成功提交。 |
| 外屏 HiDPI 源码 | 首选时序、菜单代数、失联与重试合同。17类离屏状态、15类RPC路由、15,667,200像素独立比对；旧缩放压缩帧的1000次重试机会降为1次。 |

**回归成绩：** 历史 R1–R510 与后续 R511–R1010 合计1010项，同一整合源树本地主机复跑通过；独立发布前的三个正式 GitHub Linux 门全部成功（原生模块 ASan/UBSan/LSan；AIR 为软件 Vulkan 执行）。旧 Linux 门21项正向和3项预期拒绝，UniToolKit 60/60。

[四模块完整报告](y700_turnipmetal/v120/evidence/integrated-20261231/REPORT.zh-CN.md) · [正式与本地汇总收据](y700_turnipmetal/v120/evidence/integrated-20261231/HOSTED_AND_LOCAL.json) · [R511–R1010 报告](y700_turnipmetal/v120/AUDIT_1010.zh-CN.md) · [Actions](https://github.com/MrCashmere/Y700-macOS/actions)

源码测试命令提供板级与算法级证据。Guest、Adreno 真实目标和外屏物理呈现使用各自的授权运行门；源码测试入口不安装系统、不接管设备。生产构建继续使用原有版本配对和检查。

## 开始源码工作

运行 `python3 -B y700_turnipmetal/lab.py --help` 查看 TM130 源码门。准备已固定的五份公开输入后，默认 `stage` 导出源，`bugs` 执行四组实际主机场景；命令、范围与数据格式见 [TM130 指南](y700_turnipmetal/v130/README.zh-CN.md)。`--tm120`、`--tm110`、`--tm100` 固定各自的老输入；`--tm03` 的历史匹配不变。

## UniToolKit 1.3.0

目前已发布的工具为 [UniToolKit v1.2.0](https://github.com/MrCashmere/Y700-macOS/releases/tag/v1.2.0)。本次更新的是 1.3.0 **源码**，不把未发布的工具、固件或新系统镜像称为 Release。以下是本地命令。

要求 Python 3.11+，使用标准库。进入解压后的 UniToolKit 目录可执行：

    python3 -B -m unitoolkit --version
    python3 -B -m unitoolkit candidate-status --json

Windows PowerShell 使用：

    py -3 -B -m unitoolkit --version
    py -3 -B -m unitoolkit candidate-status --json

在可信工具副本中使用独立已知的 SHA-256 校验同版本本地归档：

    python3 -B -m unitoolkit verify-release /path/UniToolKit-1.3.0.zip --expected-sha256 EXPECTED_SHA256

Windows 可先用 Get-FileHash 检查整包 SHA-256，再以 Python 工具核对 ZIP 成员、文件权限、版本及两层摘要。检查命令只读文件；设备采集另有受控入口和独立输入条件。

复验标签构建，在同提交的完整仓库根目录运行：

    python3 -B UniToolKit/test_unitoolkit.py
    PYTHONPATH=UniToolKit python3 -B -m unitoolkit release --out ../release-unitoolkit/1.3.0 --tag v1.3.0
    (cd ../release-unitoolkit/1.3.0 && sha256sum -c SHA256SUMS)
    python3 -B y700_ci/test_toolkit_archive.py ../release-unitoolkit/1.3.0 --tag v1.3.0

完整说明：[UniToolKit](UniToolKit/README.md) · [主线与工具版本身份](y700_turnipmetal/v130/README.zh-CN.md) · [候选匹配与更新保护](y700_ota/README.md) · [构建输入](y700_build/README.md)。

## 设备与资料的安全条件

只使用由厂商维护流程授权、机型匹配且来源和校验正确的输入。设备相关操作必须确认设备、分区和备份；全量安装会清空数据。请将本机校准、固件、备份、混合二进制和系统构建目录保存在私有位置，不上传至 Git、公开日志或工具 Release。项目的源码与工具归档和设备私有安装材料是不同的交付物。

## 致谢与许可

感谢 [yzddmr6/onepluspad-2pro-macos](https://github.com/yzddmr6/onepluspad-2pro-macos)、[TurnipMetal](https://github.com/yzddmr6/TurnipMetal) 的贡献者与 Y700 社区开发者。具体来源由固定提交、文件标识与各模块报告记录。

- [上游与项目许可](LICENSE) · [版权及来源](NOTICE) · [第三方许可](y700-macos/LICENSES/)
- 标记为 LicenseRef-MITNC-1.0 与 LicenseRef-MITNC-1.1 的独立适配分别适用 [MITNC 1.0](LICENSES/LicenseRef-MITNC-1.0.txt) 和 [MITNC 1.1](LICENSES/LicenseRef-MITNC-1.1.txt)。
- [Y700Keyboard（MIT）](Y700Keyboard/LICENSE)，上游代码和补丁沿用各自版权和许可。各许可不授予分发系统镜像、厂商固件或本机校准数据的权利。

本项目与 Apple、Lenovo、Qualcomm 和 OnePlus 无官方关联。
