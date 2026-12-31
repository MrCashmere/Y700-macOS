# FC TurnipMetal 1.2 源码候选：四个专项增量

这是 Y700 TB322FC 主线 1.2.0 / TM120 的源码入口，UniToolKit 同步为 1.2.0。保留经过检验的 FC 板级实现、FC8 用户态、WindowServer 1536 MiB、历史候选 0.17.1/TM03 与历史证据。旧 R1–R510 和新 R511–R1010 的 [封印报告](AUDIT_1010.zh-CN.md) 记录当时的版本和测试，不重写。TM120 的普通入口及四专项只导出或运行主机源码；生产目标、旧安装候选与其检查保持独立。

| 模块 | 本轮新增源码 | 独立验证的范围 | 必须保持关闭或未验收 |
| --- | --- | --- | --- |
| [蓝牙 H4](radio/README.zh-CN.md) | 对实际 FC shim 接入 S120 LE 地址待答/成功/拒绝状态；取消前置 TX 及未送出的 Reset 不再改已经确认的状态；关闭 TTY 时消费已收到的 scan flush 答复。 | 217 个独立场景、7722 断言；旧真实候选 890 个不符，新为 0；四个单独撤销修复的负控；198 原标准扫描、8 worker 以及原有 HCI/ATT/MTU/H4/UART/NVM/sleep/bringup。 | 未测实际 WCN7860、无线、音频、设备睡眠或固件。 |
| [Gunyah](virt/README.zh-CN.md) | 专家源 0c30318c；证据 312477c；活 DT/RM 描述转交与客体预算、清理和资源所有权。 | 35 个主机测试、S120 针脚锁；独立主题分支真实回放 libkrun 5 + EDK2 3 个公开补丁。 | 缺真实 FC RM/内存和目标授权证据；当前获准客体额度为 0，虚拟机服务未启用；不得推断 Docker/VM 已可运行。 |
| [物理 GPU](gpu_target/README.zh-CN.md) | 目标 A830/G120 接口与 host ring、SMMU、FC 1536 MiB 预算契约；提交、present、通知三者不互相代替。 | 18 条主机模拟 ring 轨迹、6038 次成功发布，32种 backend ABI 配对（1接受31拒绝）；公开 arm64e 对象可单独交叉编译、未链接。 | 缺验证过的 FC 板级目标输入、授权固件、Apple SDK/KDK、实机 GPU/输出证据；目标启用必须 BLOCKED。 |
| [外屏 HiDPI](hidpi/README.zh-CN.md) | 044f6834；保留训练后的真正 EDID 首选时序，新只读 RPC 绑定菜单代数/活动模式；修复不支持的压缩帧无限重试。 | 真正 FC 生成源的热插拔与15类RPC路由；17类状态、15667200 离屏像素比对、同一不支持帧的1000次机会，旧反复重试、新首次结束。 | FC8 真实输出转换、可安全退休的私有槽、WindowServer 逻辑模式菜单、物理 DP/锁存/显示未验收；不打开生产能力位。 |

## 如何重现

`lab.py` 普通源码子命令与显式 `--tm120` 同义。需要完整本仓历史与公开、固定的 S120（f54fbf6…）、G120（13d1782…）、Mesa（4104022…）及独立七输入目录。全部在新建的源码树之外目录输出。无需设备、账号凭据或签名包。

    python3 -B y700_turnipmetal/lab.py --tm120 bluetooth --out /new/bluetooth
    python3 -B y700_turnipmetal/lab.py --tm120 virt host --system /pinned/S120 --out /new/virt
    python3 -B y700_turnipmetal/lab.py --tm120 gpu --system /pinned/S120 --graphics /pinned/G120 --clang /usr/bin/clang-21 --out /new/gpu
    python3 -B y700_turnipmetal/lab.py --tm120 hidpi --inputs /pinned/v110-inputs --out /new/hidpi

    python3 -B y700_turnipmetal/v120/module_receipts.py --bluetooth /new/bluetooth --virt /new/virt --gpu /new/gpu --hidpi /new/hidpi --out /new/module-check.json

    python3 -Bu y700_turnipmetal/lab.py --tm120 bugs --system /pinned/S120 --graphics /pinned/G120 --mesa /pinned/Mesa --llvm /path/llvm-21 --out /new/500

普通 stage 会生成 FC Bluetooth 源码候选，GPU、Gunyah、HiDPI 的各自入口仍保留 opt-in 覆盖层，不从 host receipt 推导目标能力。公开 stack 只验证固定来宾三依赖，不自动下载；此外 GPU require-target 在缺独立目标输入时返回 3，属于预期 BLOCKED，不是安装指令。

正式 GitHub CI 的职责继续区分：旧 Linux 完整门、UniToolKit、额外专用蓝牙门、HiDPI 接在旧固定输入后、Gunyah 与 GPU 公开 ABI 主机门，以及原完整 500。每个新增专项保留有效 ASan、UBSan 及 hosted LSan；本云容器若 ptrace 阻止 LeakSanitizer，必须显式记录且不能代替正式 hosted LSan。任何真正的手机/平板、DP 屏幕、外部 firmware 与软件授权验证均未执行。没有连接或刷写设备、绕过许可、解锁、安全验证、修改 main 或发布 Release。
