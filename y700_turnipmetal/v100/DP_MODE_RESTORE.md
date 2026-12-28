<!-- SPDX-License-Identifier: LicenseRef-MITNC-1.0 -->
# 第五轮：FC 外屏切档失败后回到哪个模式？

旧候选在 4K24 正常显示时，如果同一屏幕切 4K25 失败，可能退到默认的 1080p60。问题不只是分辨率：如果屏幕更新了模式表，把那次失败的编号交给 4K30，新的 4K30 也会被菜单隐藏。这两件事已在**生成的 FC 1.0 worker 和 GOP 的离线运行**中复现和修正。板上没有实测；没有改变 TM03、分辨率上限、链路带宽、DSC 策略、亮度或固件。

对照 [同板型 donor 的 Pitfall #112](https://github.com/chenyuhao0628/legion-y700-gen4-macos/commit/cba307b31f660bbefa077d39fbe3c3f6905bf491)，从 [FC 当时的候选](https://github.com/MrCashmere/Y700-macOS/tree/85fe0040a39412ebd3729b21d607e0c6700b29ac) 独立编写了 [FC 源码变更](https://github.com/MrCashmere/Y700-macOS/commit/2d5ebc9a7df8b77c9d897802e2b590f99c592554)。取其行为要求，不复制对方补丁、链路配置或设备观测数据。原代码、许可和版权说明保留。

## 哪些改，哪些不改

| 主题 | 旧 FC 实际上怎样做 | 本轮决定 |
| --- | --- | --- |
| 已确认模式 | `DpDrain.inc::runModes` 只为共享坞特定 QHD 请求尝试先前模式；普通失败可能跳过它。 | `dp_mode_restore.prepare` 仅在 TM100 展开 `FcModeDrain.inc`。仍是同一连接、端口/租约/代际有效、非 reset，且先前时序确实不同，才按「请求 → 上次确认 → 默认」尝试。原有停流尚未确认时不能前进；真实重接不复用上一台显示器的模式。 |
| 失败模式去重 | `Y700Dp.h::Menu` 已会在重发实际模式表时隐藏拒绝项、拒绝旧代际。但是之前以模式编号的位永久屏蔽本连接，编号复用会错杀不同的时序。 | 为各有界槽保存失败的 `Timing`。编号和时序仍匹配才继续隐藏。观察到同一编号现指向不同的时序才清除此记录；未增加动态分配。 |
| 对外发布与 VSync | GOP 已按实际已确认的 mode table/generation 发布；换档时已有清空 VBL 截止和校准周期的代码，成功后才报告实际宽度/刷新率。 | 不另造 catalog，不改真实时钟或复制 donor 的 VSync 标志。新增回放校验旧周期清零、停流中不对外声称成功、回退后实际发布 3840×2160@24 或最终默认 1920×1080@60。并非用逻辑分析仪测量显示时序。 |
| 长期尺寸不匹配 | FC 路径里 `fUnfinished` 也用于等待 latch/fence 或 UBWC 呈现；`fExtPending.poll` 可能仍有真实资源待归还，不能等同于 donor 的单独尺寸拒绝。 | **不照搬固定重试次数。** 本轮未证明持续尺寸不符在 FC 没有性能问题；独立构造仅尺寸错误、排除等待 fence 的场景后再评估。本轮不把它记为已修。 |

## 主机回放结果

两个二进制实际编译使用 FC 的 service、Menu、GOP 和原端口事件夹具；外屏、链路训练结果与寄存器是替身。每个二进制在独立进程中执行五个场景。表中计数是**每种编译配置**，而不是不同物理显示器数。

| 场景 | 检查数 | 前 → 后不符 | 实际比较 |
| --- | ---: | ---: | --- |
| 直接切档 | 8 | 2 → 0 | 4K25 失败应先试 4K24，GOP 发布 4K24 而不是默认。 |
| 延后停流 | 14 | 2 → 0 | 3 次待停流期间不增加训练或公布新模式，确认后才恢复。 |
| 新档和旧档均失败 | 8 | 1 → 0 | 依次请求、新训练旧档一次、最后默认；无无限循环。 |
| 等待期间断线重接 | 12 | 0 → 0 | 新连接用自己的默认和代际，可以再请求同编号模式；这是既有对照，不计为修复。 |
| 在线复用模式号 | 8 | 3 → 0 | 同一槽改为 4K30 后，新模式能列出、请求并正式成为当前。 |

普通配置 + 坞选项配置：**每侧合计 100 个显式判断，旧 16 项不符，现 0 项。** 同一份测试另外有建连、建立初态等先决断言，不计入 100。旧版 10 次进程运行中 8 次准确触发预期失败；“旧版验证完成”不是旧版功能通过。新版没有无条件缩短或忽略停流。旧和新 `--display-out` 中 panel / dp / cursor / color / bands 五组均通过；新增场景解释了旧套件全绿仍可有此缺口。两次均无 ASan/UBSan 诊断；LSan 未测试。Apple 框架一组 **BLOCKED**，不是通过。

[机器收据](coverage/dp-mode-restore.json)列出真实代码树、两侧生成的关键文件、日志 SHA-256、工具链和命令结果。显示报告内含运行耗时，**重跑的整份 JSON 摘要不保证相同**；判据是实测断言数、错误数、源码身份和各组状态。那次新报告的 SHA-256 为 `56340a65c3202bcef91ba45bef38ceaf33624507253b86890eede60d8e9bbada`。工具不会执行或信任报告内代码；报告结构和摘要本身也不能证明硬件运行。

## 如何复现

在仓库根目录，S/T/L/E 分别指向干净的 Git checkout：系统 `4c19514fc7847b5dd0d81e6828c0347e28923fb3`、TurnipMetal `ccfdb6065efaf92800ea349ca9f4d16937202f92`、legacy 系统 `c5dee36fa8637bc6b558168fc0609f5ae8750547`、同板型 Elden `7852d821cf7c3cbd8ce0e70f8d89fdf22c5aaf76`。**用绝对路径**；OLD、A、B 也须为尚不存在的绝对路径，位于仓库外。本轮显示组不需要 Mesa 或设备。Linux 以 GCC 14.2 运行：

```sh
export ASAN_OPTIONS=detect_leaks=0 Y700_HOST_CXX=g++ Y700_HOST_CC=gcc
git worktree add --detach "$OLD" 85fe0040a39412ebd3729b21d607e0c6700b29ac
python3 -B -u "$OLD/y700_turnipmetal/lab.py" --tm100 --system "$S" --turnipmetal "$T" --legacy "$L" --elden "$E" --display-out "$A"
python3 -B -u y700_turnipmetal/v100/dp_mode_restore.py --staged-dp "$A/dp" --prior
python3 -B -u y700_turnipmetal/lab.py --tm100 --system "$S" --turnipmetal "$T" --legacy "$L" --elden "$E" --display-out "$B"
```

只读展示新报告（EXPECTED 为**你那次**可信构建独立记录的摘要）：

```sh
PYTHONPATH=UniToolKit python3 -B -m unitoolkit candidate-status --version 1.0.0 \
  --display-report "$B/display-verification.json" --expected-sha256 "$EXPECTED" --json
```

仅为源码集成：不代表 macOS 框架实际发布行为、物理线材/显示器/VSync、目标驱动加载、TB322FU 或任一新机型已验收。不随附系统、实物固件、设备校准、安装包、主机临时产物或发布标签。
