# 主线 1.2.0 与 UniToolKit 1.2.0 版本身份

本次同步主线源码身份及工具源码发行身份。固定的历史安装材料继续使用其自身版本。

| 入口 / 文件 | 身份 | 约束 |
| --- | --- | --- |
| 根 VERSION、UniToolKit/VERSION | 1.2.0 | 工具核对源码版本与标签，既有 ZIP 不能只改名或改标签 |
| lab.py 默认入口 | 1.2.0 / TM120 | stage/native/air/bugs/四专项使用纯源码和主机模型；显式 --tm120 等价 |
| lab.py --tm100 / --tm110 | 1.0.x / 1.1.0 源码入口 | 各自固定公开输入、源码回放和报告模式 |
| CANDIDATE_VERSION、工具 pack 和 verify-candidate | 0.17.1 / TM03 / 26C62 | 历史镜像和 KC/DT/App 匹配；候选格式、厂商授权、校准及清盘确认不变 |
| y700-macos/VERSION | 0.14.0 | 固定内部上游身份，不随外层项目标识重写 |

## 根 VERSION 消费点审查

- `UniToolKit/unitoolkit/release.py` 读取根 VERSION 核对项目源码，同时从 CANDIDATE_VERSION 单独检查旧候选；工具归档的 VERSION 来自 UniToolKit/VERSION。清单中的 toolkit_version 与候选 version 是独立字段。
- `UniToolKit/unitoolkit/cli.py` 的 candidate-status 默认查询 1.2.0/TM120，default_package_version 与兼容别名仍为 0.17.1 / TurnipMetal 03。TM100 报告只接受显式 1.0.0/1.0.1 选择，TM120 拒绝复用旧报告。
- `y700_peripherals/y700_release.py` 独立读取 CANDIDATE_VERSION；固件字段、KC 依赖、Project 和 App 版本的核对逻辑不改。内部 y700-macos 子树有自己的 VERSION。
- `y700_turnipmetal/texture_bundle.py` 与 `metal_candidate/stage.py` 使用根 VERSION 参与本地源码/构建缓存键，使不同源码身份分离缓存；原有输入摘要、选定板型和构建配对规则继续检查。
- 旧镜像制作和完整回读命令仍交给历史解析器；TM120 普通源码子命令不会由于附带 --boot 参数而降入历史镜像解析器。

## 可复现验证

    python3 -B y700_build/test_host_tools.py SourceRoutingTests
    python3 -B y700_peripherals/test_release.py
    python3 -B UniToolKit/test_unitoolkit.py
    PYTHONPATH=UniToolKit python3 -B -m unitoolkit release --out ../release-unitoolkit/1.2.0 --tag v1.2.0
    python3 -B y700_ci/test_toolkit_archive.py ../release-unitoolkit/1.2.0 --tag v1.2.0

本地入口行为测试五组通过；旧 KC/DT/App/Project 组合验证为 1 个匹配通过、252 个混合和 3 个旧组合拒绝，1.2.0 不作为旧固件标识。工具 60 项测试涵盖真实默认版本、原有安装版本、错标签、镜像版本及旧显示报告拒绝。公开 Linux 和 Windows x64 任务对精确主线源码和同一个工具 ZIP 执行验证；三条源码门继续检查 R511–R1010、蓝牙、HiDPI、虚拟化和 GPU 主机源码。历史证据保留其原始版本和提交。

发行资产仅为 UniToolKit 源码 ZIP、两个外部摘要文件和中文说明。系统镜像、固件、传感器参数及设备备份不属于工具发行内容。
