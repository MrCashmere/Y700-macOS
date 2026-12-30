<!-- SPDX-License-Identifier: LicenseRef-MITNC-1.0 -->
# FC 方向输入：音量键随角度的可选源码适配

## 结论

[系统 eab7b85](https://github.com/yzddmr6/onepluspad-2pro-macos/commit/eab7b85ccc8e548d4d5722307e09a2b97501ba13) 加入方向音量键和 HID 释放确认；[f7690e4](https://github.com/yzddmr6/onepluspad-2pro-macos/commit/f7690e4cbca077bf85d3a5d144d05a09bbda91e7) 增加重叠按住和丢报告测试。正式 1.1.0 的 [99331e4](https://github.com/yzddmr6/onepluspad-2pro-macos/commit/99331e481e921dc66d8beecd07b71fb02007fefb) 随后调整了 latching/daemon 接口；本轮保留 FC 原先可用的 ErhaiTouchHID 角度属性与原输入线程，并独立保留前一版的发送确认语义。未引入新的截图组合键或更改现有电源键、消抖策略。

已知 FC 板上 RESIN 是 volume down、GPIO6 是激活低电平的 volume up，**电气定义不等于四个屏幕朝向的机械按键位置**。因此不继承 OnePlus 的 0°/270° 映射。默认导出 fixed：逻辑键与原代码完全相同，并且不查询旋转服务。可选实验仅导出有明确方向配置的源码；真正启用必须先确认 TB322FC 实物的机械键位和旋转角度。

FC 生产源 y700-macos/drivers/board/erhai/input/ErhaiButtons/ErhaiButtons.cpp::poll：消抖/键状态仍以**物理**用法位为准，只在进入已有 PowerKey::report 之前映射逻辑音量用法。首次出现一组新的音量按住事件时读已有 PAT_PROPERTY 的 0/90/180/270；重叠按住不改变此前映射。无效/缺失属性保持上一映射。发送失败时不会提前认为某个 HID 用法已经释放：若新物理键复用尚未确认释放的用法，只暂时抑制该用法；确认后再报告，不抑制旁边已持续按住的键。没有持续轮询方向、触控参数、刷新档位或方向默认设置变化。

## 复现

需要干净的公开系统 v1.1.0 完整检出（至少包含 eab7b85），本仓库原始 main 906b98e8 Git 对象以及 Python 3.12+、C++20 编译器：

    python3 -B y700_turnipmetal/v110/timing/run.py --system /path/to/oneplus-7e6ee04 --out /path/to/new-fc-direction

--swap-profile 可选 fixed（默认）、0,90、90,180、180,270、0,270。非默认值表示源实验在该两屏幕角度翻转**逻辑**音量键；只用于校准后源码候选，并非发布支持表。源导出共 17 个文件及 direction-replay.json；固定输入检出与路径检查失败、验证失败或已有输出目录即停止。仅导出这一模块、测试及许可，不覆盖仓库源文件或现有系统、触摸/电源服务。

## 主机证据

- ASan+UBSan 下，编译实际 FC 原/新 PowerKey::report 调用、映射和角度读取函数（IOKit 对象和 HID 发件模拟）；使用独立的按键状态与送达确认参考状态机。五配置 × 七角度含无效/服务缺失 × 8 物理键组合 × 2 ack 状态，穷举三事件链，并加较长出错序列及对导出的掩码的检查。共 **7,024,640** 序列、**63,222,033** 断言；原路径对新增方向功能的比较有 **2,990,912** 个不匹配，新路径为 **0**；fixed 相对旧路径为 **0**；意外角度属性查询、模拟对象释放均无问题。在该 Linux 运行器的 ptrace 限制下只关闭 LeakSanitizer，ASan/UBSan 保持启用。
- 重编原 FC buttons_host.cpp，保留 SPMI 观察通道模型、HID 描述符、电源键与消抖；修正陈旧的 OnePlus 电气键位预期并遍历全部 **65,536** raw 组合。buttons_host: all passed。
- 各自验证默认 fixed 和仅供测试的 0,270 源导出；除实际掩码头外，其余 16 源文件哈希完全一致。宿主证据可重复生成，并非两项真实物理校准证明。
- Apple kernel/IOKit 链接、真实键位、睡眠后方向变化、系统旋转锁和混合触控实机表现仍待验证。本功能未改刷新率、触控变换、方向 daemon 或截图组合；不能以这项宿主回放证明任何硬件档位。

脚本/宿主测试按仓库许可；基于上游 BSD-2-Clause-Patent 方向按键实现的适配保留其 SPDX，导出含原驱动许可证以及项目 LICENSE/NOTICE。
