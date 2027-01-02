# TM130：拯救者 Y700 四代的 1.3.0 源码集成

**可交付的是 FC 源码和主机验证工具，不是可刷入的 1.3.0 系统。** 发行中的 UniToolKit 1.2.0、历史安装候选 0.17.1 / TM03 / 26C62 与本组 1.3.0 源码身份互不替代。本目录不会执行设备 I/O、安装、签名、上传或更新固件。

## 固定输入

| 构件 | 精确版本 | 选择理由 |
| --- | --- | --- |
| [系统 S130](https://github.com/yzddmr6/onepluspad-2pro-macos/tree/58fbb28c3de8e10b79753f79461ecf30169f9f17) | 58fbb28c3de8e10b79753f79461ecf30169f9f17 | 上游 v1.3.0；从 Git 对象读取其 TurnipMetal lock，而非取任意 main |
| [GPU G130](https://github.com/yzddmr6/TurnipMetal/tree/59a4371f7d77ec0a1c6a22aea0a7f6aa04f89cd7) | 59a4371f7d77ec0a1c6a22aea0a7f6aa04f89cd7 | ABI3：驱动、后端、编译器、内核 core 及接口头一起换 |
| Mesa / LLVM | 410402205e4a54f6b596f30afbfa48903b2a574b / 21.1.8 | S120 和 S130 的 Mesa 基础对象相同，补丁表不同。按 G130 原顺序应用 66 条再最后应用 FC 9001；不是只比较文件名 |
| 已有公开 FC 旧板级输入 | c5dee36fa8637bc6b558168fc0609f5ae8750547 / 7852d821cf7c3cbd8ce0e70f8d89fdf22c5aaf76 | 仅复用原项目声明且核对过的板级源码。不会读用户设备、校准或镜像 |
| 项目基线 | cf005115a2d38e364fbd815438f20564612f3bd7 → 5910837720e40f71ca633b46d8f33f77fa05954b | 保留上一轮已提交的诊断、触控意图、键盘几何及证据；不把既有 500 轮再计作新增 |

## 变更与边界

| 路径 | 采用、保留或拒绝的内容 | 能验证什么 |
| --- | --- | --- |
| GPU ABI、family 和 XR10 | G130 原生 GpuAbiVersion=3 与共享事件；不与 G120 ABI2 混搭。独立 FC policy 接入真实 Capabilities.mm；普通应用可查询 Apple4–7，WindowServer 仍限 Apple1–3，XR10 不被放开给 WindowServer | 实际编译的 G130 内核 core + upstream GPU host rig、FC policy，各自测试来源清晰。真实 IOSurface/Metal/IOKit 链接、物理显卡和桌面帧率不是主机结果 |
| FC 预算 | 从 S130 导出带 FC budget guard 的 board 文件，沿用 1536 MiB WindowServer 预留。没有合格的 FcVerifiedGpuInputs.h 时不伪造替代品 | 项目板级输入、实际显存预留及 FC8 选择保持分离；不能通过 donor 的内存或外屏数据认证 Y700 |
| Mip/队列/编译器 | 作为完整 G130 graphics 源导出，包含 mip/view、调度器队列生命周期、sampler、0070 寄存器合并优化；保留 FC9001 零工作负载和编译并发限制 | 逐补丁实际应用，stage 收据锁定结果树。上游 blur 时间或一次排队尾延迟不能算本机性能证据；R150 已覆盖 ±0，不把它重复计为新 bug |
| 帧时间与 VSync | 旧 GPU retire 第三个字段是 IRQ/poll；新格式按 ring 解释并有 pointer-only 事件。保留二者边界，不允许跨协议、跨时钟或无法区分的同号 fence 做归因 | 真实 FC 源帧分析器、合成受控环、可复现的本地解析与配对。设备摘要只是来源声明；同一 JSON 仅改排版不构成两场测试 |
| FC 视频 HFI / VT | 以已有 FC video candidate 和短 GOP 修复为基础，移入 empty RAW 返回、IRQ clear 后的消息唤醒、VT 队列通知与失败清理。保持 FC 时序、肖像几何、token/RAW 所有权与原有错误处理 | 实际 FC 解析器、回调和生产 helper 主机测试；未生成或验证 Apple 签名的 VT 插件 |
| 板级温度遥测 | 当前 poll 单独汇总有效采样；失效撤销属性，CPU 聚合不把一个有效域冒充全部；SCMI fast/slow 路径按各自约束处理 | 验证可用性、消失/恢复及并发保护；不改变原厂电源、温控、断电阈值、用户安全或认证策略 |
| 继续沿用 | 1.2 的 H4、Gunyah、FC8 / 外屏 HiDPI 和上一轮触控/OSK 仍由各自原 gate 检查，实际入口和源版本保留 | 软件回归不等于物理蓝牙、视频解码、客体启动或外屏成功；没有把这些既有项重复算作 1.3 新功能 |
| 明确不移植 | OnePlus 的整板、OTA、电池/充电、风控或维护流程；没有适用证据的面板/触控 DMA 地址、ACPI/固件、私有校准、认证状态、OSK 跨应用权限 | 不推断 FC 可锁 BL 启动，不推断 FU 可用，不改变安装资格。现有受保护入口保持原状 |

G120 对所有进程仅宣布 Apple1–3；G130 的区别是普通应用多出 Apple4–7，**不是**“减少 FC WindowServer 原来暴露的 family”或“已经提升 FC 帧率”。源里的 mip/队列优化与实际应用性能是两个需分别验收的命题。

## 离线复现

使用干净的完整项目 Git 克隆（保留旧 FC 导出所需祖先对象），Linux、Git、Python 3.12+、GCC/G++ 14 或等效兼容工具。从头准备的唯一联网步骤是下载上述公开固定源码。输出目录必须尚不存在，且不在输入树里。

```sh
i=/absolute/new/tm130-inputs
bash y700_turnipmetal/v130/prepare.sh "$i"
export CC=gcc-14 CXX=g++-14 PYTHONDONTWRITEBYTECODE=1
export ASAN_OPTIONS=detect_leaks=1:halt_on_error=1 UBSAN_OPTIONS=halt_on_error=1
python3 -Bu y700_turnipmetal/lab.py stage --system "$i/system" --graphics "$i/graphics" --mesa "$i/mesa" --out /new/tm130-src
python3 -Bu y700_turnipmetal/lab.py bugs  --system "$i/system" --graphics "$i/graphics" --mesa "$i/mesa" --out /new/tm130-audit
```

若旧源码不位于 Mesa 的相邻目录，可显式传 `--legacy DIR --elden DIR`。新版 `bugs` 执行 GPU、显示、外设、系统四组、每组 500 个不同命名的输入，不是做 2,000 次全量编译，也不复用前一版本输出。主汇总严格验证 R1511–R3510 连续、每个名称唯一、每次预期值和实测值一致、源码前后未变，再写 `verification.json`、`rounds.jsonl` 和各组收据。预期的拒绝通过代表“正确拒绝”，不是底层功能成功。LSan 若被系统 ptrace 阻断，只可显式分记本地 ASan/UBSan 与 LSan 受阻；正式 CI 在其余组保留 LSan，单独对上游 tests/host-tests.toml 明确禁用 LSan 的 GPU 永久地址空间 host rig 设 TM130_GPU_MODEL_NO_LSAN=1，既不掩盖其他组错误，也不将该项标为 LSan 通过。历史 AIR 或其他模块不可冒充新的 2,000 项。

启用完整 LLVM/Clang **21.1.8**、Mesa 编译依赖（Meson、Ninja、Bison、Flex、Python Mako、PyYAML、libdrm 开发头等）后，可额外运行原生上游 **285** 个 G130 AIR/软件 Vulkan 方法。单独记账，与 G120 的 271 及四组 host 轮数不同：

```sh
LP_NATIVE_VECTOR_WIDTH=256 JOBS=3 python3 -Bu y700_turnipmetal/lab.py --tm130 air \
    --stage /new/tm130-src --mesa "$i/mesa" --llvm /usr/lib/llvm-21 --out /new/tm130-air
```

另有 `lab.py board --system S --graphics G --out NEW`，执行真实 FC 内存预算、G130 ABI3 与 S130 环行为的主机回归；可选 `--clang /path/to/clang-21` 仅生成 freestanding、未链接的 arm64e 对象。

历史 `--tm120` 的 `stage/native/air/bugs` 仍选其原始 S120/G120，使用该版参数。独立 H4、Gunyah、HiDPI 与 frame-profile 入口兼容旧调用。UniToolKit candidate-status 的默认为 TM130；显式 1.2.0 仍指 TM120，打包匹配始终独立。
