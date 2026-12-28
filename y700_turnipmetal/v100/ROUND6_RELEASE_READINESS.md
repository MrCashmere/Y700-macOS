# 第六轮核验：哪些工具可以复现，哪些发布条件还没满足

**2026-12-28。结论：没有发布 TM100 1.0.0；本轮不建议从现有 main 发新版。** [正式 v0.17.1](https://github.com/MrCashmere/Y700-macOS/releases/tag/v0.17.1) 与 [本轮实际测试的 main](https://github.com/MrCashmere/Y700-macOS/commit/f80aa81bc4c47f194dcb4f5e5d540b5fc73696e2) 不是一个提交。新代码可以稳定生成 UniToolKit 源码 ZIP，但正式集成测试的清单还没有通过。以下均为在新克隆、干净工作树上重新取得的结果，不引用前五轮的运行收据。本报告及 README 更正本身不是待测提交的一部分。

## 1. 两个都叫 0.17.1 的 ZIP

| 来源 | 字节 | SHA-256 | 运行 candidate-status |
|---|---:|---|---|
| 公开 v0.17.1，`7fd1e81b41c9795f7cb82776fdac843db0c66813`；本地从标签重建并与已发布摘要比对 | 83,362 | `9b4dfcabf3417b82f694e597f0657a7f7d6d84e656394ea438209aba8efddd15` | 命令不存在，退出 2 |
| main，`f80aa81bc4c47f194dcb4f5e5d540b5fc73696e2`；在两个独立空目录本地生成，未发布 | 86,780 | `e5edadfb91be8b1cbbf77ea783b7c87a1f387e640a465ca1a034c741c794a63b` | 默认显示 0.17.1/TM03；显式 1.0.0 显示实验源码 |

两次 main 打包的 ZIP、旁挂摘要、`SHA256SUMS`、`RELEASE_NOTES.md` 均逐字节一致；自包含源码复包和 55 项 UniToolKit 测试通过。两版执行 `--version` 却都显示 0.17.1，所以不能凭文件名或版本号判断有没有新命令。不要替换正式资产；上表 main 的摘要只属于这个精确提交，连包内 README 改动都会产生新摘要。

**下一版仅建议给 UniToolKit 工具源码使用新的补丁版本，例如 0.17.2，不是系统 1.0.0。** 在原代码上直接指定 `release --version 0.17.2 --tag v0.17.2` 已实测被正确拒绝（退出 1）。当前工具版本、两份 VERSION、默认匹配版本、部分测试及发布说明耦合；应先明确区分工具版本与默认 TM03 匹配版本，并做新旧档回归。新发布说明要明确写出新子命令和来源差异，不沿用旧标签说明。

## 2. 本次实跑结果

Linux x86_64，Python 3.12.16、GCC 14.2、Clang 19.1.7（按入口选择）。[机器可读收据](coverage/round6-source-release.json) 含四个干净源码输入的完整提交、对应主机测试组、退出状态和报告摘要。

| 入口 / 能力 | 本轮结果 | 不能从中推出什么 |
|---|---|---|
| TM100 显示 | panel / DP / cursor / color / bands 五组 PASS、无 sanitizer 报告。新生成的报告由真正的 UniToolKit CLI 核对为 `HOST_PASS_WITH_BLOCKED` | 依赖 Apple SDK 与框架的 panel-frame-personalities 仍 BLOCKED；没有显示器、色度仪或板上帧率证据 |
| TM100 媒体 | 视频启动、零拷贝、编码、IRQ 4/4；音频数据源、路由、时序及恢复等 11/11；相机与 ISP 2/2 | 非硬件录屏、出声、成像或 ISP 验收 |
| TM100 Metal4 | 90,000 组拷贝组合；53 项绑定；1,784 次有效描述符转移，含 80 次原地操作，别名 memcpy 为 0 | 不证明目标驱动链接、GPU 执行、Metal4 全量一致性或性能 |
| TM100 输入和外设 | 触摸/笔 6/6；笔充 1/1；传感器 5/5；USB 模型 2/2；实体键 65,536 种样本；Wi-Fi 5,041 组 TX | 非物理触摸、笔充功率、传感器校准、USB 互操作或无线吞吐 |
| 默认 TM03 | Wi-Fi 与原生触摸 runner PASS；显式选择可用 Linux 编译器后，显示测试输出 60 条 PASS，随后因缺 CoreFoundation/CoreGraphics/IOKit 而中止 | 显示整套 **BLOCKED**，60 条输出不算 60 套测试。媒体入口依赖绝对路径 `/usr/bin/clang`，在本主机 BLOCKED |
| 默认完整 CI 入口 | **FAIL，未运行任何计划任务**，首错是下节的清单缺项 | 不能用 TM100 分项通过替代自己的整套 CI |

## 3. 为什么暂不发布

从仓库根目录运行 CI 工作流同款 `python3 -Bu y700_ci/run.py <新报告目录>`，在 [inventory.py](../../y700_ci/inventory.py) 登记检查处退出 1，首错为：

```text
ValueError: unregistered host test: y700_turnipmetal/v100/test_bundle.py
```

逐项对照 [suites.toml](../../y700_ci/suites.toml)，新增而没有登记到现有任务的五个文件是：`test_bundle.py`、`test_driver_contract_gate.py`、`test_fc_chain.py`、`test_stage_inventory.py`、`test_target_object.py`（均在本目录）。在编译器/平台检查之前就触发，因此**换台 Mac 本身不能解决该清单错误**。本轮没有改动或运行这五个目标链路测试来强行放行；也未将它们算作通过。修复后还需在 macOS runner 上跑完整计划，报告非零实际执行数并逐项核对。不要放宽登记规则，不要把夹具名挂在没有执行该夹具的任务上。

[本提交的 GitHub Actions 记录](https://github.com/MrCashmere/Y700-macOS/actions/runs/52270076615) 没有可用的测试步骤输出；本地清单错误是独立发现，并非对远端取消的原因判定。本轮未重跑远端 CI。

## 4. 复现本次最短核查路径

以下均从待测提交的仓库根目录运行；`OUT` 指向仓库外的空白工作目录。源码 ZIP 复验只用标准库和合成测试，不访问设备。

```sh
git rev-parse HEAD
git status --porcelain
PYTHONPATH=UniToolKit python3 -B -m unitoolkit candidate-status --json
PYTHONPATH=UniToolKit python3 -B -m unitoolkit candidate-status --version 1.0.0 --json
python3 -B UniToolKit/test_unitoolkit.py
for d in a b; do
  PYTHONPATH=UniToolKit python3 -B -m unitoolkit release --out "$OUT/$d" || exit 1
  python3 -B y700_ci/test_toolkit_archive.py "$OUT/$d" || exit 1
done
diff -qr "$OUT/a" "$OUT/b"
python3 -Bu y700_ci/run.py "$OUT/tm03-full"
```

TM100 依赖的精确提交见收据。设 `SYSTEM`、`TURNIP`、`LEGACY`、`ELDEN` 分别指向对应的干净源码目录。按平台设置可用 C/C++ 主机编译器；本次 TM100 使用 GCC/G++，ASan 保留但未启用 LeakSanitizer。每个输出目录须尚不存在。

```sh
export Y700_HOST_CC=gcc Y700_HOST_CXX=g++ ASAN_OPTIONS=detect_leaks=0
python3 -Bu y700_turnipmetal/lab.py --tm100 --system "$SYSTEM" --turnipmetal "$TURNIP" \
  --legacy "$LEGACY" --elden "$ELDEN" --display-out "$OUT/display"
for lane in video audio metal4 camera touch pen-charger sensor buttons wifi usb; do
  python3 -Bu y700_turnipmetal/lab.py --tm100 --system "$SYSTEM" --turnipmetal "$TURNIP" \
    "--$lane-out" "$OUT/$lane" || exit 1
done
```

确认有对应来源的主机报告摘要后，再用 `candidate-status --version 1.0.0 --display-report <报告> --expected-sha256 <对应摘要> --json` 读取。时长是运行时观测量，后续运行 JSON 的摘要可能不同；它不要求不同主机的时长逐字节一致。没有创建 Release、标签、设备镜像、安装包或真机验收记录。
