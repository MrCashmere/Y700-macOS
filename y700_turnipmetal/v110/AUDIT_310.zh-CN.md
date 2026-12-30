# R211–310：把 FC 的 ADSP 电源请求与 1.1.0 RPMh 接口配对

**能合入的是普通电源接口的源码改动，不是 donor 的二进制修补。** 显式 `--tm110` 入口现在生成 TB322FC 的 ADSP 调用源，给 CX、MX 两条 rail 各自投票，并保留撤销失败的那一条供重试。新增 100 个具名离线场景、原 210 轮和 UniToolKit 6 个只读候选状态测试均在同一远端功能提交重跑。**不据此认定设备可启动、GPU/Wi-Fi 恢复或能刷机。**

|身份或结果|本次记录|
|---|---|
|起点|[08b245f](https://github.com/MrCashmere/Y700-macOS/commit/08b245f1e1c1708569c326307177928b47212013)|
|受测提交 / Git tree|[f3995f5](https://github.com/MrCashmere/Y700-macOS/commit/f3995f598349c6118cba68d843d47c2393cae8de) / `9e14a5f8cdabef1374aaaeeb0408840a5b7c32f0`；从远端重新检出，无本地修改|
|正式门|21 次正常通过、3 次按设计拒绝、1 项 Apple CF/IOKit 框架在 Linux 未执行|
|前序轮次|R1–10、R11–110、R111–210 均重新运行；不是重复计入本轮的 100 项|
|宿主|Linux x86_64、GCC/G++ 14.2；本轮普通 C/C++ probe 为 UBSan 且禁止发生错误后继续；历史门按各自既有 ASan/UBSan 配置执行（不计 LeakSanitizer）|
|新增 100 项|R211–310 精确连续，100 个具名场景、0 个未满足预期。既包括正常行为，也含期望拒绝/旧码反例，不等于 100 项硬件功能修复|
|证据|[摘要](evidence/audit310/summary.json) · [逐轮源、实际、预期与日志摘要](evidence/audit310/R211-R310.json) · [生成清单](evidence/audit310/adsp-source-manifest.json) · [原始日志及回执 ZIP](evidence/audit310/host-evidence.zip) · [SHA-256](evidence/audit310/SHA256SUMS)|

## 一、为什么不能只看符号名

历史 FC 的普通声明是 `sm8750_rpmh_proxy_arc(addr,level)`，撤销用 `UINT32_MAX`；1.1 提供方定义为 `(voter,addr,level)`，按 **voter × rail** 分配代理槽，level=0 才表示释放。旧代码和新代码的 C 符号名字相同，不能凭一个符号存在就认定参数正确。R291 把两个真实声明置于同一 C-linkage 作用域，宿主 C++ 编译器按预期给出类型冲突；R292 换成生成声明后通过。这是有定义的编译级对照，没有故意执行不匹配的函数调用。

- [miaoyu 同板提示 6078a40](https://github.com/miaoyu114514-coder/Y700-macOS/commit/6078a4024af87638e9c7085ebffe5fb64685efd7) 把这组接口列为实机回归线索。对方报告的 GPU/Wi-Fi、34 项 Metal、117.6 FPS 均不计入此报告。未移植其特定版本对象修补或对象指纹。
- 实际基线：[FC 历史调用者](https://github.com/MrCashmere/Y700-macOS/blob/08b245f1e1c1708569c326307177928b47212013/y700-macos/drivers/soc/power/Sm8750Power/Sm8750Adsp.cpp#L1263-L1289)；[固定 OnePlus 1.1.0 调用者](https://github.com/yzddmr6/onepluspad-2pro-macos/blob/7e6ee045c7da64aacc8f24fb7ec8e6a7ea2e34e0/drivers/soc/power/Sm8750Power/Sm8750Adsp.cpp#L1267-L1290)；[提供方第二段公开补丁](https://github.com/yzddmr6/onepluspad-2pro-macos/blob/7e6ee045c7da64aacc8f24fb7ec8e6a7ea2e34e0/kernel/patches/xnu-12377.121.6/local/arm64-keep-a-rail-s-proxy-votes-when-the-HLOS-votes-again.patch)。另核对 1.0.1（c19de4b）：该提供方补丁 SHA-256 与 1.1.0 完全相同（4cf2751c…），它也采用三参。本报告编译自 1.1.0；ZIP 中 provenance.log 保留两端完整摘要和 FC 全文件差异位置。
- 输出基于历史 **FC** 全文件，仅修改普通电源声明、`soccpProxy` 内调用和紧邻的说明，不导入整份 OnePlus ADSP。SoCCP 的 voter=51 取自源码常量；四个源调用表达式（两次申请、两次撤销），不是八个独立源码调用。档位查询仍用 `UINT32_MAX` 表示“查最高”，它与**撤销时传入驱动的 0** 是不同层面的值。
- `adsp.image_base/image_size` 和 `sensors.reserved["adspslpi"]` 同时核对为 **0x9ee00000、0x03a80000**。保留 FC 的原 board 文本。按固定 Git blob 校验源输入与工作树，生成后为各文件记 SHA-256；保留原授予与许可正文。独立入口的两次导出及正式 `all` 的 power 路径导出逐文件相同。保留历史 TM03 与默认源码，不改变默认安装选项。

## 二、第二个问题：上游的三参版本也会遗忘撤销失败

提供方持有最多 8 个普通投票槽。一次发送失败时，提供方会恢复先前槽内容。上游三参 caller 则在发出两次撤销后无条件清空本地两条记录。于是“第二次撤销返回成功”与“槽真的释放”可能相反。这里没有假设真实设备发生错误：宿主在确定的那一次发送上返回错误，同时直接读取编译进探针的真实 provider 槽状态。

|同一测试时序|未修复三参 caller|FC 修复后|
|---|---|---|
|CX 撤销失败、MX 成功，之后再撤销|第二次说成功，CX 仍占 1 槽（档 2），没有再次发出请求|只向 CX 发一次撤销，余 0 槽|
|MX 撤销失败、CX 成功，之后再撤销|第二次说成功，MX 仍占 1 槽（档 3）|即使 CX 已清空，仍能只撤销 MX，余 0 槽|
|同一轮两条撤销均失败|旧实现会清掉记录|两条记录仍在，显式重试都成功后才清空|
|仅一条申请成功；那条的第一次撤销又失败|不把“未申请的那条”当作已成功申请|R304 两个镜像场景均运行：先观察真实已占槽，经由有选择的重试，最终只剩另一独立 owner；不是只看布尔值|

实现没有无限自动重试；后续主动重新申请时，先尝试撤销遗留记录，仍失败则拒绝覆盖。不同 owner、不同 rail 及 HLOS 的自身票互不替代。它修复的是**调用方账本的一致性**；缺少后续调用时，不能声称硬件一定自愈。R296 比较实际 mock transport 每次收到的最终 provider 数据字，不用预填预期值来代替观测。

## 三、哪些是真实生产源，哪些是夹具

|轮次|实际编译/执行|夹具和边界|
|---|---|---|
|R211–230|从生成的 FC 全源逐字截取普通 `soccpProxy` 与 voter 常量，搭配真实 `QcomRpmh.c` 解析和选档|分配器、cmd-db 读取、底层返回值用宿主替身；错误点和独立预期可复现|
|R231–250|固定补丁中真实 `sm8750_rpmh_proxy_arc` 普通事务体及三项真实 helper：raised / own_vote / proxy_slot|锁、硬件 transport、存储结构只保留探针需要的字段，不是内核内存布局证明。容量、owner 竞争、自身票、回滚逐例核验|
|R251–270|真实 FC 命令数据库解析和档位选择函数|程序构造的小型命令数据库；不读原厂或用户数据。测试正常、边界、空输入/错误拒绝，不推导固件兼容性|
|R271–290|纯函数实际生成和回收 TCS 命令描述数组|比较数组的偏移、数据、掩码和顺序；两代布局与 7 个 TCS 测试范围内**没有写寄存器**|
|R291–310|旧/新编译声明、真实 caller 和 provider 联合链接的宿主共享库、FC 配对/导出门|R291 属预期编译失败，R297/299 是旧实现公开反例而非新修复功能；R305–308/310 属错误输入或已有输出拒绝。重复导出是可复现性，不是额外硬件功能|

数据里的每个 `id` 对应一个预先区分的场景，不把一个向量内的每个字节或断言都记作一轮。ZIP 内 `new100/Rnnn.json.gz` 逐项保存实际输出与独立预期；较长数组不塞进简表。三组正式门预期拒绝明确区分于正常通过。旧 R1–210、探针编译器输出、正式门收据和校验收据均保留，未把旧报告挪过来当新结果。

## 四、复现

使用测试提交的干净完整检出，按[现有说明](README.md)准备七个固定公开输入。`INPUTS` 是包含 `system110` 等子目录的绝对路径，`OUT` 在仓库外，以下所有输出目录必须不存在。

```sh
export CXX=g++ Y700_HOST_CXX=g++ Y700_HOST_CC=gcc
export ASAN_OPTIONS=detect_leaks=0:halt_on_error=1 UBSAN_OPTIONS=halt_on_error=1
python3 -B y700_turnipmetal/lab.py --tm110 adsp --system "$INPUTS/system110" --out "$OUT/source"
python3 -B -u y700_turnipmetal/lab.py --tm110 audit310 --system "$INPUTS/system110" --out "$OUT/new100"
# 只复验某一累积阶段时支持 --through 230 / 250 / 270 / 290 / 310。
```

完整正式门及历史组复现命令见 [R210 报告](AUDIT_210.zh-CN.md#复现与解读)。将其 `HEAD` 固定为上述 **f3995f5**，在同一干净提交依次运行 `all` / `ci/host.py receipt` / `selfcheck` / `audit100` / `audit210`。UniToolKit 执行 `test_unitoolkit.CandidateStatusTests` 六项，只读查询，不冒充安装/打包全流程。本轮产物 SHA：

|对象|SHA-256|
|---|---|
|FC_source_sha256|`837e6aae421dfef128d38bd39336cbbd719c4d5902bfbe11ce3b84d1abb3e14c`|
|adsp_stage_sha256|`a0da28a72485d446e3a90c626662ca98bc53897f7b918ea668987eddd7812c66`|
|round_receipt_sha256|`60794a74bdfc71b984ad5995fb70ae8f7ba192d6cba67ef9cb03aa47b7102c3b`|
|full_receipt_sha256|`51af4dcad0fd70de07501b35b672846b442e8e7dedbe08a02fc7b2ccbef27d01`|
|archive_sha256|`0889f38d849264080e7701513148ce357cd0648f3dc855a66ec7f659f2f5634f`|

## 五、结论边界

新回归精确证明上述源码和宿主模型契约，不是发布候选的设备验收。配套授权的 Apple SDK/KDK、目标 kernel collection 链接、Apple CF/IOKit 运行时以及真实 FC/FU 设备均未验证。本次没有构建或修补目标对象/系统镜像，没有做设备连接、刷写、签名、BL、授权、启动链或反回滚工作，没有发布 Release/tag，也没有修改 main 或 CI。实际恢复时序、无线/图形运行及各 SKU 可启动性继续保持未验证。
