<!-- SPDX-License-Identifier: LicenseRef-MITNC-1.0 -->
# TM110 专用公开源码主机 CI（候选）

这是一套独立于历史 tm03-host.yml 的 Linux **部分源码**核验。旧 CI 的 161 组完整计划与安全门不变；新 CI 不执行历史设备类、系统链接或安装分支。候选工作流保存在本目录，不会自动加载；维护者审阅后方可复制到 .github/workflows/tm110-host.yml。本次没有发布或上传产物。

## 两段式执行

- prepare 仅从 5 个硬编码的公开 HTTPS 地址获取 7 份固定 Git 对象/检出；系统与图形新端点分别保留完整 104、32 个提交的比较区间和旧端点，Mesa 官方仓库固定到 4104022。无动态 tag/main、submodule、登录、私有文件或 release asset。不运行获取的脚本。
- run 从本地固定输入调用 TM110 的 all 主机入口，关闭 Git 按需联网，要求本项目 clean HEAD、全部 pin、完整元数据清单、16 个源码 replay 主函数登记（另有 runtime 生成的 refresh 回放与固定 upstream hazard/retirement fixture）、报告完整与每个日志 SHA-256 一致。另单独运行 UniToolKit 的只读 CandidateStatusTests。没有假设系统级网络沙箱；准入脚本只调用审阅过的本地 test 路径。
- 第三阶段 Linux 预期 21 个普通通过、3 个**预期拒绝**（混配 + 10-bit target + async target 返回 3）、1 个 Apple CF/IOKit 明确 BLOCKED。普通 exit非零、拒绝错误地成功、sanitizer报告、缺失/额外 lane 或变更日志都会失败。该收据不允许 complete_1_1_0 成为 YES，不代表实机/安装包。完整 LLVM/Mesa AIR 长实验仍为独立复现，不计作本 workflow 已跑。
- push 仅限用户专用 astra/turnipmetal-1.1.0-integration-20261230；workflow_dispatch 也要求同一 repo/ref。GitHub 可能要求默认分支已有相应 workflow 才提供手动触发按钮，本候选不改变 main，不依赖该按钮。权限 contents:read、checkout 不持久化凭据、固定官方 Actions SHA、无发布/上传/缓存步骤。若 Ubuntu runner 没有 gcc-14/g++-14，工具链预检明确失败，不联网运行部署脚本。

本地示例：

```sh
export CC=gcc-14 CXX=g++-14 Y700_HOST_CC=gcc-14 Y700_HOST_CXX=g++-14
python3 -B y700_turnipmetal/v110/ci/host.py prepare --inputs /absolute/path/new-public-inputs
python3 -B y700_turnipmetal/v110/ci/host.py run --inputs /absolute/path/new-public-inputs --out /absolute/path/new-host-report
```

已备齐固定检出时可运行 check 与 run，使用七个具体路径覆盖 --inputs 中的默认目录：--system101、--system110、--graphics101、--graphics110、--legacy、--elden、--mesa。所有输出必须是源码目录外不存在的新路径。若仅核对之前生成的报告和日志，使用 receipt --report .../verification.json --expect-commit <完整受测提交> --expect-tree <该提交的完整 Git 树>（不将旧报告作新源测试）。

## 已独立验证的 CI 准入证据

2026-12-30 Linux x86_64 云独立工作环境：

| 门 | 实际结果 |
|---|---|
| 原 CI run.plan / inventory.audit（不执行测试） | 161 计划未变；277 路径 owner 映射、69 touched、214 历史外路径保持旧范围；第一次公开 partial clone 补 blob 189.006 s，禁网热复验 0.247 s |
| 原主线至本分支新增命名测试发现 | 唯一命中已登记的 UniToolKit/test_unitoolkit.py → gates.unitoolkit；旧规则不会把本分支所有新 replay 纳入，所以新增独立 12 个 native main 清单；发现未登记的 UFS 文件时曾正确拒绝 |
| UniToolKit CandidateStatusTests | 6/6，3.922 s |
| 新候选工作流上下文和收据 | 3/3 错 branch/repo/event 拒绝、7/7 错报告拒绝、12/12 native 文件登记；Python AST、6 个 YAML steps、4 个 Bash 语法通过 |
| 真实 prepare 新目录 | 五个公开 HTTPS 来源、七个固定 Git 对象/检出与 136 提交/375 路径清单实测通过（44.315 s）；同一新目录禁用 Git 网络重验成功（1.148 s） |

上述验证是本机 CI 脚本语法、准备步骤、收据与发现门的实际证据，不是 GitHub Actions 已运行的证据。工作流仍待审阅启用；主机所有新 lane 的实际结果请看对应完整 aggregate report 与提交，不复用旧 161/161 作为本分支运行结果。

收据 v2 不再接受无下游身份的旧报告：本地 Git 对象须证明受测 commit→tree，执行前后必须是同一干净完整树（涵盖共享 v100 及本仓其他目录）。编译器配置、版本、目标、Python/Git 和日志哈希一起保留。不是测试软件真实性的签名。

收据 v3 在原 v2 的精确 commit→tree 之外，用受测 Git 对象重建每一项 integration_sources SHA-256，拒绝篡改、缺项和伪造路径；按实际受测 runner 的 schema 选择 lane 集，v2 旧证据在旧精确提交仍可验证，新树不能降级旧门数。新增五个普通门和两个必须拒绝的 target 门，均只在主机执行。仍无 GitHub Actions 启用、目标框架或设备验证。

实际 v3 全量本地跑：`4734cd40311fb82e450e08d0b6e5c465d70de299` → tree `f368410cf0160dbc19b125c9e71fd0f143e06d1c`，196.678s，21普通 PASS、3 expected rejection、1 Apple BLOCKED，Toolkit6/6。49 源哈希与24原始日志均以精确 Git 对象和独立调用者提供的期望身份核验。见 [v3 原始回执](../evidence/full-v3/verification.json)。完整下游历史对象是既有 source generator 的输入；浅/partial clone 缺历史 blob 会离线 fail closed。应先准备完整公开历史，再禁用按需联网重跑，不跳过缺件门。
