<!-- SPDX-License-Identifier: LicenseRef-MITNC-1.0 -->
# 第二轮 FC 候选来源链（实际完整源树 / 合成收据回放）

## 原问题

首轮普通 `--stage` 的 1,369 个文件包含显示适配辅助头，并**不包含**另一步 `--display-out` 生成的 DpuFlip/NativeGopDisplay/DP worker 与 relock。旧 `--driver-objects-out` 又在新的临时目录生成源，没有要求消费已复验的源树。旧 `bundle.py` 只证明参考 bundle 与其上游 pin/清单/SDK/ABI 配套，不能判断它是否含 FC 改动。

## 不混淆的三种入口

- `--stage`/ `--display-out`：保持原独立源码/host 测试意义。旧 54 组与 AIR 历史回执不重新记成当前版本跑过。
- `--fc-source-root`：从无未提交改动的确切集成 commit 生成 `generic/` 与 `display/`；后者包含实际 FC DpuFlip.cpp、NativeGopDisplay.cpp、Sm8750Dp.cpp/Bridge.h/DpRelock.h。双子树独立封存，外层又记录系统/GPU/Mesa/legacy/Elden/FC baseline/集成 commit 和两子树收据，并封存整个根。文件清单只在测试前生成；运行模型产生的二进制/日志不混入。可选择无 Mesa 生成源树用于审计；正式对象构建必须含固定 Mesa 头。
- `--driver-objects-out`：拒绝旧式临时重建。要求有独立 root SHA、集成 commit 与源树路径；编译前后复核，读实际已封存源和 Mesa 头，51 个 .mm 源都生成 exact object/dependency receipt，并记录 SDK 整树摘要和 Clang/flags。使用的源与 SDK 内容必须在构建期间静止。
- `fc_chain.py link`：使用真实 linker，按固定上游 link recipe 的同一框架、版本和 runtime libraries 顺序，严格使用已查源摘要/依赖和 arm64e 平台的 51 个对象、单一 `libadreno.a` 以及合法 SDK，核实 SDK 实际树、编译时头、linker 与 archive 的独立摘要。完整记录预期等于实际的 argv，每个对象和链接后 executable 的摘要。没有 dynamic lookup、自动签名或安装。
- `fc_chain.py verify-bundle`：首先复核以上源、对象、归档与链接收据，保留原参考 bundle 所有内容/ABI/SDK/编译器 identity 核查，再要求 bundle 内驱动 executable 字节与先前真实链接输出相同。**正常签署也可能改变字节；当前没有可信授权签署转换收据入口，此时应失败/保持 BLOCKED，不能靠忽略签名区或重算已变产物的“期望值”强行通过。**

本链只证明 user's Metal driver 链接字节与实际源码输入的受信任构建收据配套。完整 FC 显示源码身份已绑定，但并未编译链接 FC display kext；backend archive 本身仍要求用户提供由实际合规构建独立取得的可信摘要，不证明它的 Mesa 构建全过程。合法 SDK 和 linker 不自动获取；严格 SDK 文件树中出根链接会失败。各阶段的 SHA 必须从可信、独立保存的实际构建结果取得，不可从待查产物自算自证。本链非数字签名或设备授权。

## 实际第二轮回放

真实四个公开来源 checkout + Mesa 头和 docs/license.rst 的配对 source exporter 成功生成 **1,686 普通文件**（包含两子树收据）。用该实树作 source lookup，合成 51 项对象收据和链接/包清单（复用一个真实 public C leaf Mach-O 作为重复占位；明确不作为 driver 构建物）。实际回归验证 21 条反例：普通 generic-only、错误 commit、显示源改动、只重封外层、显示子收据交换、上游对象收据无 FC 字段、另一根、缺单元、错 flags/source、缺 MetalRange 依赖、错 Arguments.h、仅通过 reference gate 的别的最终 bytes、缺链接 source binding、错 SDK 树、混入对象收据、错链接顺序、缺链接参数、错后端清单、后端字节改变、链接输出改变。合成正例和回退复核通过；原 reference gate 15 负对照、真实四种平台对象测试亦通过。该回归**没有真实目标 SDK、链接器调用、签署或设备结果**；测试夹具不写入仓库作为生产收据。

## 可复现路径

S/T/M/L/E 分别为 inputs.toml 中系统/GPU/Mesa 的 pin、legacy c5dee36fa8637bc6b558168fc0609f5ae8750547、Elden 7852d821cf7c3cbd8ce0e70f8d89fdf22c5aaf76 的 Git checkout。

```sh
V=y700_turnipmetal/v100
python3 -B "$V/run.py" --system "$S" --turnipmetal "$T" --mesa "$M" --legacy "$L" --elden "$E" --fc-source-root new-fc
# 保存上述实际输出的 FC_SOURCE_SHA256 / FC_COMMIT：
python3 -B "$V/fc_source.py" new-fc --expect "$ROOT_SHA" --commit "$COMMIT" --require-mesa
# 用公开 Clang 实编的 freestanding arm64e/macOS26.0 .o 作为显式测试夹具：
python3 -B "$V/test_fc_chain.py" new-fc "$T" /path/to/public-leaf.o "$ROOT_SHA" "$COMMIT"
# 以下需要真实合法且准确匹配的本地 SDK/工具，未在本轮执行成功：
python3 -B "$V/run.py" --system "$S" --turnipmetal "$T" --driver-objects-out new-objects \
  --fc-source new-fc --fc-source-sha256 "$ROOT_SHA" --fc-commit "$COMMIT" \
  --sdk "$SDK" --sdk-settings-sha256 "$SDK_SETTINGS_SHA" --target-clang "$CLANG21"
python3 -B "$V/fc_chain.py" link --help
python3 -B "$V/fc_chain.py" verify-bundle --help
```

不连接设备，不改 main，不创建可刷包。以合法真实 compiler/backend/Mesa、SDK/KC、系统共享缓存和 driver contract 的后续独立验收继续。
