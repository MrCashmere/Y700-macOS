<!-- SPDX-License-Identifier: LicenseRef-MITNC-1.0 -->
# TB322FC：OnePlus 1.0 / TurnipMetal ABI 2 独立源码候选

这不是已发布的 Y700 1.0 系统或可刷镜像。原来的 v0.17.1 / 26C62 / TM03 默认路径不变。这里编译成对的真实源码，使用模拟寄存器、总线和主机内存；不连接设备，不取系统镜像、固件或密钥。

## 固定输入与运行

在独立目录取得公开 Git 检出；把三者分别切换到 [inputs.toml](inputs.toml) 的完整提交。需要 Python ≥3.12、Git、Bash、C11/C++23、ASan/UBSan。推荐 Clang；上游官方配方使用 PATH 里的 cc、c++。相对路径从仓库根目录计算。省略 --mesa 时不会编译真实 shader_abi.h，不计作该项通过。

    python3 -B y700_turnipmetal/v100/run.py --system ../oneplus --turnipmetal ../turnip --mesa ../mesa
    python3 -B y700_turnipmetal/v100/run.py --system ../oneplus --turnipmetal ../turnip --mesa ../mesa --stage ../fc-v100-src

--stage 仅在新目录展开固定 Git 对象，并生成 candidate.json。未跟踪的文件及工作树修改不进入候选。目录中 soc/ 只是 GPU 集成所需的系统源码切片，绝不能作为完整 OnePlus 或 Lenovo 镜像组装目录。turnipmetal/ 的编译器、后端、内核 ABI、驱动源来自同一 pin；不使用 main 替代正式 pin。已编译的旧对象不能放入候选。

## 已接入

* 在 1.0 SoC glue 的实际 include 路径放入本地 I 档案的板级表和四个固件长度/摘要（不是固件字节）。本档案只接受原记录的 SoC 639 和 FC 固件身份，不导入一加的第二个 SoC 身份或不同的 ZAP 摘要。候选使用固定 WindowServer 1536 MiB 预留。本阶段不证明其他 SKU。
* 1.0 的 GPU ABI 2、A830 四环、真实内存/调度器和稀疏映射合同成对编译。分别运行上游的 SoC 四环与独立核心模型。测到的硬件交互是模型，不是实机。
* 新的显示适配将同一 FC mode / DP / sleep 事务分发到 DISPLAY 与 EXTERNAL 两个独立槽。由于 provider 取峰值的最大值而不是相加，两路并发时必须保留旧版双扫描所需的**总**峰值；失败的 prepare 恢复两路，不能清掉 STORAGE 或 CPU 的票。代码复用本地原有锁、准备、回滚和不确定锁存策略。默认 v0.15 仍只发一个 DISPLAY 槽。
* ASan / UBSan 成对测试检验同一设备接口下的独立用途，包括 CPU/存储/两路扫描、半程失败恢复、休眠、事件、资源、页表及软件渲染队列。环境不支持 LeakSanitizer 时可独立报告，不得将此计作泄漏测试通过。

## 不能从这一步推出什么

未提供或认证配套的 Apple SDK/KDK、dyld shared cache、独立实物 GPU 固件/板级镜像；没有构建内核集合、Metal bundle 或 BOOT.BIN，也没有证明完整 Display/USB/PM 对象可在 26C62 或 26C91 互换。GPU 资源保留在真机上、显示双链路扫描、真实稀疏纹理渲染、睡眠唤醒都仍要独立评估。完整 Mesa 后端及编译器构建不由这些小型测试替代。不存在刷机/解锁/设备写入口。

源码出处：yzddmr6/onepluspad-2pro-macos v1.0.0、yzddmr6/TurnipMetal 正式 pin、Mesa 固定版本，原有逐文件 SPDX、LICENSE、NOTICE 随原树保留。本地适配遵循仓库的 LicenseRef-MITNC-1.0。

常用入口：`python3 -B y700_turnipmetal/lab.py --tm100 --system /path/system --turnipmetal /path/turnipmetal --mesa /path/mesa`。它不会进入原有的系统制作/刷机流程。加 `--backend-out NEW_DIR` 可单独编译 pin 的 Mesa/Turnip 宿主编译器、后端并实际运行 fake-kernel 集成测试，需要上游声明的 Meson/Ninja/C/C++/Python 依赖和时间；不是 Apple Metal dylib 或真机 GPU 测试。

候选的五槽投票使用独立 C 链接名，不为旧三个槽保留别名。两个方向各有成功与失败链接对照，确保不可能用候选的入口悄悄链接旧 CPU 对象。另把固定版的真实 UFS hold/release、thermal setFrequency 与 FC 显示并在同一个真实 provider 测试，并对授权等待、双路退订、CPU 槽及失败回滚独立观察。完整 kext 间可见性仍需目标 KC 链接证明。板上原有 Frame/Layout 与固定 SurfacePixels/GpuFrame 同编，包含两个横竖 raster、线性尾像素、UBWC 临界值、base/cursor、超时及空帧。

### 现成 bundle 的只读核对（不制作、不签名、不安装）

使用 `python3 -B y700_turnipmetal/v100/bundle.py --help`。需供应合法构建产生的 TurnipMetal.bundle、同次 TurnipMetal.json、未签名前的编译器文件、MacOSX26.1.sdk 的 SDKSettings.json、独立可信记录中的 manifest SHA256 和容器 image ID。上游的 compiler.identity 用**未签名**编译器和 shader_abi.h 生成，不能对打包后已签名 dylib 直接计算。校验器核对记录中的每一个文件、芯片、GPU ABI、LLVM、SDK、镜像，以及缓存 identity；不会放行额外文件或符号链接。通过只表示配对，**不表示厂商授权、代码签名、API/真机验证**，不应把自己现算的清单哈希充当来源证明。开发树使用其他芯片、不同 Metal pin、Mesa 或缓存时不混搭。

Mesa 宿主环境如已安装 SPIRV-Tools，原工具可能让 Meson 自动发现可选反汇编库，但最终静态链接没有带上它。候选把该可选项固定为 disabled；SPIR-V→NIR 的正常编译路径和 ASan/UBSan 保持开启。宿主后端与目标 macOS arm64e 编译器/Metal bundle 分开记录。

### 板级保留与边界

* USB 仅回移同一处行为：休眠请求尚在队列而 USB 线程仍醒着时，随后到达的 On 取消旧 Off。完整 FC 处理函数保留本机三参数 off、IRQ/configured、控制器借还及双口路由逻辑；测试使用 1.0 的真实函数夹具重放两种反转，不替换 OnePlus 的端口/PHY 调谐表。原始 PAN 模型可由 `bash y700_dual/test_pan.sh` 独立检查；完整 HostLoan 包装仍需要原本的 FC stock_phy.inc（不随候选提供）。
* K1 浮动键盘仍为本机实现。延迟归还焦点的回调携带代数；视图隐藏、撤权、切换原生模式或接收者结束时取消，新窗口不会被旧回调恢复。没有读取目标编辑框、不读取用户键入文本，不执行 Apple 输入法或替换为 donor K2。测试编译完整 Keyboard.m→arm64 Mach-O 可重定位对象；未运行 macOS 图形会话、未证明只读输入框交互或中文输入法可用。
* GPU 表固定的是 **Y700 基线所使用的源文件**，并不代表所有编目内容都来自 FC 实测。头文件本身注明 OPP 等历史上来自 OnePlus Android/Linux。仅 639 的 SoC ID 和四份模型级固件的长度/摘要通过源代码合同；未包含固件、未从本候选证明 FC 校准正确，更不推导 FU。
* `--stage` 成功才公布新源目录，错误 pin 不留下可被误当作结果的半成品，已有目标目录拒绝覆盖。provenance/、soc/、turnipmetal/、mesa/docs/license.rst 和独立组件 LICENSE 保存来源与条款，文件原有 SPDX/归属继续有效。勿向仓库提交 SDK、系统/设备镜像、私有调谐和签名材料。
