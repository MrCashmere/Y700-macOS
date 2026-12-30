# TurnipMetal 1.1.0：TB322FC 源码十轮自检

**结论：修了两个 Wi-Fi 请求状态机问题，其余八轮扩展了回归证据，没有据此修改运行逻辑。** 在与旧 1.1.0 生成文件逐字节相同的回放中，固件将扫描请求移出队列时有 6 个断言失败，请求号绕回时有 40 个失败。修正后，这 46 个失败全部消失；同一组 500 个检查没有其他失败。这是 FC 的离线源码结论，不是 1.1.0 已经可以安装或硬件已经正常。

| 审计对象 | 固定值 |
|---|---|
| 分支 | `astra/turnipmetal-1.1.0-integration-20261230`；没有合并 main、创建 tag 或发布 Release |
| 审计起点 | [c475cf2](https://github.com/MrCashmere/Y700-macOS/commit/c475cf2c58cec0c18eab91f9c54ac89918448884)。这是先前证据提交；本轮重新在干净检出执行了它的全量入口，并记录了它实际生成的 FC 文件。[本轮 c475 基线的 24 份日志和收据](evidence/selfcheck10/baseline-c475cf2/)与终点证据分开保存。原有 `evidence/full-v3` 测的是 `4734cd4`，不与本轮混用。 |
| 两项修复 | [d3cab33](https://github.com/MrCashmere/Y700-macOS/commit/d3cab3315039adcd008e298f9456df2e112e2bc9) |
| 五组独立参照与受控反例 | [00d9fff](https://github.com/MrCashmere/Y700-macOS/commit/00d9fff1cf61c720cb346a70246bb8e925d4ba5e) |
| **全部功能源码受测点** | [029540e](https://github.com/MrCashmere/Y700-macOS/commit/029540e0be96ff01010861427475215bedbcef2d)，完整 Git tree `c42dcbea57ad1403d2eb9aba454e06c5d6258a39`。重新从 GitHub 取回后建立干净 detached checkout。此报告及附带收据另作证据提交。 |

## 十轮结果：先说明对照是谁，再读数字

「旧 1.1.0」是被修复代码的真实失败。「历史实现」是项目先前替换的算法，比较只说明新增用例能辨别差异。其余「故意改错」只发生在临时副本中，用来确认断言有判别力；不是发现了原实现的缺陷，也不进入驱动。计数单位随行而异，请勿把不同子系统相加当设备通过率。

| 轮 | 具体问题与实际检查 | 候选结果 | 对照结果 |
|---|---|---:|---|
| 1 | **Wi-Fi 命名扫描结束统计**：出队、启动失败、正常完成，所有 3×3 首次/重复终止事件。检查一次请求只记一个结果，重复事件不重新记账。 | 27 次，0 错 | 旧 1.1.0：6 错 |
| 2 | **Wi-Fi 请求号绕回**：从 `UINT32_MAX-1` 起，跨 3 个 ticket，考虑是否命名、是否能扫描及扫描是否成功共 8 种组合；验证调用方可见返回值和 answered/result。 | 108 次，0 错 | 旧 1.1.0：40 错 |
| 3 | **DP 传输单元与时序**：对 RGB8 的 4 种链路速率×1/2/4 lane，比较时钟门槛前、门槛上、门槛后，交叉同步极性与隔行/分离同步；用独立整数式验 MVID、TU 精确分数、MSA 几何及拒绝时清零。 | 2,820 次，0 错 | 故意把 TU 分母加一：180 错 |
| 4 | **FC8 内屏布局与拼缝预算**：用真实 display/color 的 Layout.h 和 SurfacePixels.h 对照 6 种宽×5 种高，测试压缩与非压缩、对齐与非对齐起点、正好够/少一字节的缓冲区、最后一行可见像素和双侧 seam 预留。 | 3,390 次，0 错 | 故意去掉 seam 带宽预留：11 错 |
| 5 | **GPU hazard 等待关系**：真实 HazardTracker，7×7 对执行单元，不同资源或同一资源、前后读/写、tracked 与 untracked、同 encoder 与跨 encoder；检查返回的 barrier、take 后清空及写标记。 | 11,760 次，0 错 | 故意不等待先前的读者（WAR）：147 错 |
| 6 | **PCM FIFO 中途调音**：同一批 13 帧分两次读，在中间改变输入音量或静音，覆盖环形缓冲区回绕与不同分割点；每个样本对独立 Q15 舍入参照。 | 18,720 个新样本，0 错 | 历史 pre-gain 路径：3,228 错；不是 c475 的新故障 |
| 7 | **充电遥测新鲜度**：读合同/状态两个独立标志与通知待处理位；测试过去时间、同一时刻、有效期内、恰逢到期、已过期，也覆盖接近无符号时间上限。 | 560 次，0 错 | 故意把两个到期边界从含等号改为不含：20 错 |
| 8 | **UFS 普通槽和恢复预留槽**：1–32 个槽，每种 768 步；用独立布尔占用表对照单个/批量分配、部分容量不足时全退、held 时不动、重复释放、空闲掩码、恢复槽及峰值。 | 24,576 步，104,321 次检查，0 错 | 故意少记批量分配峰值：4,970 错 |
| 9 | **音量键方向与长时丢 ACK**：5 种 profile×32 组确定序列×128 事件；跨多次物理按放、旋转、未知方向和电源键短按，最长连续 11 次未确认报告。用独立按键账本核对每次生成的 HID 报告。 | 20,480 个新事件，0 错 | 历史固定方向路径：7,338 错；默认方向配置没有改动 |
| 10 | **编译器 binary32 中点邻居**：0–1023 的半整数，加 2 的幂附近的样本；两种符号、中点及相邻两个可表示数，逐位与 `std::round` 比较（含负零；计数为调用数而非唯一值）。 | 6,378 次，0 错 | 旧 graphics101 的 roundAway：1 错；不代表真实 shader 执行结果 |

### 为什么这两处需要改

* 旧 `nameScanEvent` 对 Dequeued 设 `done=true`，却没有记入 `ran/refused/late` 任何项。后续重复通知又因 done 被忽略，最终这次请求从汇总里消失。现在按「未执行」记一次 `refused`，不伪报一次成功扫描。
* `liveAskAdd` 旧代码直接返回自增的 32 位 serial；绕回零会撞上协议中表示「没有待处理请求/本次没有新完成」的零。现在跳过零，序列为 `UINT32_MAX → 1 → 2`。不改变正常请求编号、后台刷新周期或实际无线参数。
* 原 c475 生成的 `Sm8750Wifi.cpp`（SHA-256 `efbf7f8cd48d1bad0aa3a7d5b25cccbc884c2ce22737e49c64d57fe11e65c305`）不变。`WifiNameScan.h` 从 `8ef778a8b6e2804fbb103aff6a11ca0bbafec92883c2f48d600d8be310313f90` 到 `7e4e72112ccc76b1ec775c75130efe2ede7fd76a8a199c4d9dce4c9af29e8894`。入口用固定的旧哈希约束回放，不是手写近似旧状态机。
* 同一组 500 次检查：更早 TM100 路径 56 错（旧用例 10、新用例 46），c475 上是 46 错（旧用例 0、新用例 46），改后是 0 错。没有把历史已有修复计入本轮。检测真实固件跨两次复用同一 scanId 才到达的陈旧事件仍缺证据。

## 复现与审计入口

在上述源码提交建立**干净**检出，取七个本地公开 Git 输入，目录布局及固定 SHA 见 `ci/host.py:PINS` 及 [全量收据](evidence/selfcheck10/full/verification.json) 的 `source_inputs` 字段。以下命令使用与本次运行相同的入口和参数；路径变量由复现者指定。两个输出目录必须是不存在的外部目录，不能把历史输出直接作为新结果。

```sh
export CXX=g++ Y700_HOST_CXX=g++ Y700_HOST_CC=gcc
export ASAN_OPTIONS=detect_leaks=0:halt_on_error=1 UBSAN_OPTIONS=halt_on_error=1
python3 -B y700_turnipmetal/v110/ci/host.py check --inputs "$INPUTS"
python3 -B -u y700_turnipmetal/lab.py --tm110 all \
  --system101 "$INPUTS/system101" --system110 "$INPUTS/system110" \
  --graphics101 "$INPUTS/graphics101" --graphics110 "$INPUTS/graphics110" \
  --legacy "$INPUTS/legacy" --elden "$INPUTS/elden" --mesa "$INPUTS/mesa" --out "$FULL"
python3 -B -u y700_turnipmetal/lab.py --tm110 selfcheck --stage "$FULL" --out "$TEN"
python3 -B y700_turnipmetal/v110/ci/host.py receipt --report "$FULL/verification.json" \
  --expect-commit 029540e0be96ff01010861427475215bedbcef2d --expect-tree c42dcbea57ad1403d2eb9aba454e06c5d6258a39
(cd UniToolKit && python3 -B -m unittest -v test_unitoolkit.CandidateStatusTests)
```

* 第 1/2、6、9、10 轮分别复用 `--tm110 wifi-scan / audio-gain / orientation / graphics` 的真实生成或提取入口，包含在本次全量执行内；[原始日志](evidence/selfcheck10/full/)分别是 `fc-wifi-scan-lifecycle.log`、`fc-capture-gain.log`、`fc-volume-orientation.log`、`compiler-cohort.log`。十轮入口直接读取已校验的日志，不会把重新读日志说成新增一次测试。
* 第 3/4/5/7/8 轮由 `selfcheck/run.py` 编译并运行 [probe.cpp](selfcheck/probe.cpp) 的五个模式，输入仅为固定的 FC 头文件和传递依赖；每种模式又在隔离目录重新编译一个有意改错的版本。编译失败、崩溃或 sanitizer 报错都不算成功检出。每次编译参数、头文件摘要、受控改动、返回码及计数均在[十轮收据](evidence/selfcheck10/verification.json)。
* 运行环境为 Linux x86_64，GCC 14.2.0，Python 3.12.16；完整编译器目标和版本记录在收据中。round 10 的标量 replay 使用 UBSan、关闭 fast-math 和 FP contraction；额外五组原生探针使用 ASan+UBSan。本轮不声称做过泄漏检查。
* UniToolKit 的候选状态和版本边界另跑 6 项，见 [UniToolKit 状态回归](evidence/selfcheck10/unitoolkit.log)。输入身份核验是系统 104 commits/275 路径、图形 32/100；本地测试入口盘点 17，收据拒绝反例 28/28。这些不算十轮中的硬件功能数。

## 尚不能下的结论

没有硬件、未做 Apple 目标链接，未验证系统能启动。Linux 没有 Apple CF/IOKit 的运行时，`fc-panel-frame-personalities` 明确保留 BLOCKED。10-bit 与异步提交仍是条件性宿主实验，FC8 内屏布局通过不等于启用它们。GPU 同步只观察编码出来的屏障，不是 GPU 实际缓存可见性；充电只观察已有状态是否新鲜，不是协商快充；UFS 只观察队列账本，不是读写介质、掉电恢复或吞吐。没有改动六配置兼容性声明，没有刷机、写分区、联网扫描、运行固件、上传镜像或发布。

## 封存结果

干净终点全量实际执行：**21 项正常通过、3 项按预期拒绝、1 项 Apple 运行时阻断**。24 份原始已执行日志均重新核对摘要；sanitizer 诊断计数为 0。功能源码 stamp 共 51 项，受测 Git tree 另覆盖全部跟踪文件。十轮补充入口通过；特意用 c475 的有效收据冒充终点时，得到非零退出且未产生输出。

| 收据 | SHA-256 |
|---|---|
| [本次 c475 基线](evidence/selfcheck10/baseline-c475cf2/verification.json) | `d257b2887addd3f229a45b38bcf2618b7eee8bf8d41f949ad99cb5bdca0bec4e` |
| [本次终点全量](evidence/selfcheck10/full/verification.json) | `908538f8a7cbd7b45ee43db0db4fe58df41494e61c67b88f57863a70559f1e7b` |
| [十轮逐项结果](evidence/selfcheck10/verification.json) | `b9d8e53a598b3cfbc8ac2b8db4b3894692688cd28785c0f73ed2de82b2545eda` |

下载后可在 `y700_turnipmetal/v110/evidence/selfcheck10` 内运行 `sha256sum -c SHA256SUMS` 核查封存的两次原始日志和收据；这属于文件完整性校验，不是重新执行测试。
