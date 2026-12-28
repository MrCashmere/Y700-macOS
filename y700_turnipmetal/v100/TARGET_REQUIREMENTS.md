<!-- SPDX-License-Identifier: LicenseRef-MITNC-1.0 -->
# FC 1.0 目标构建与真实驱动静态合同的合法输入

这不是目标镜像构建成功报告。下列识别值来自固定 OnePlus 1.0 Git 对象的 `pins/kernel-build.lock.toml`、独立 TurnipMetal 1.0 pin、FC现有配置。没有获取或发布任何Apple系统二进制、设备备份、私有固件、密钥或证书。

| 独立输入 | 官方固定值 | 作用与合法取得要求 |
|---|---|---|
| macOS SDK | Xcode 26.1 `MacOSX26.1.sdk`, SDKSettings.json SHA256 `5129596158c8ed65953feb9f40eac98e74c8e4fcf5acb5629a0642f3f65663ff` | 51个目标 Objective-C++ TU 及 Foundation/Metal/IOSurface/IOKit 声明；须由有权使用的开发者从 Apple 官方 Xcode 提供本地真实SDK，不以宿主stub替代 |
| KDK 工具输入 | `Kernel_Debug_Kit_26.5.2_build_25F84.dmg`, SHA256 `faef4393becf65c88a2791770904909babf1826d23d2ea478bf878a6417851ab` | 上游固定内核构建工具输入，和部署的桌面KC不是同一个build；合法 Apple Developer Tools |
| iPhoneOS SDK | `iPhoneOS26.5.sdk`, SDKSettings.json SHA256 `6d01ffc01efe09ccb1bbaf5e90a96a34b07bfe049ee77e7352303984193f83f0` | 上游内核构建的独立SDK；不把macOS SDK或宿主头冒充 |
| 实际部署 desktop KC | macOS 27.3.1 / `26C91`, `kernelcache.release.mac17j`, SHA256 `0c825660283362c6cfaf03a042f4d3e819d1c83d75b9d8fef980db0965157b87` | 真正部署的内核集合输入，须有权使用、身份匹配；不从另一机型或现FC 26C62错配 |
| 桌面系统身份 | `root_code_sha256` = `91e87032e380aecbfb32dfcf9536c18d18aa16568cb2b36adf379940102dabdf` | 配对合法真实macOS系统与其shared cache，不能仅凭版本名称 |
| 编译器/驱动及运行库 | 正式 `ccfdb606` + Mesa `41040220` + LLVM21.1.8 + 真实本地已链接arm64e `MH_BUNDLE` TurnipMetal，配套 compiler/cache identity | 此分支已构建公开软件后端/编译器与宿主模型，尚无合法SDK输出目标驱动或真实链接 |
| FC 板级输入 | TB322FC原厂匹配合法校准、板级设备信息/预留图、供应链授权固件与匹配 KC 组件 | 原FC reserve/ADSP范围存在未闭合原host断言，不猜数值、不用OnePlus或FU的数据替换 |

Apple公开入口：Xcode [Apple Developer Downloads](https://developer.apple.com/download/all/)，KDK/SDK精确名称及摘要以上游锁文件为准（本分支未下载安装）。`27.3.1 26C91` 桌面系统与 KDK 25F84 工具输入不能互相替代；当前生产 FC 26C62/TM03 依然不动。

## 真正运行 formal driver-contract（需要合法完整输入）

```text
python3 -B y700_turnipmetal/v100/driver_contract_gate.py \
  --system ONEPLUS_V100 --turnipmetal FORMAL_TM_PIN \
  --bundle AUTHORIZED_LOCAL/TurnipMetal.bundle \
  --record TRUSTED_BUILD_RECORD.json --record-sha256 INDEPENDENT_RECORD_SHA256 \
  --image-id sha256:IMMUTABLE_BUILD_CONTAINER_DIGEST \
  --sdk-settings AUTHORIZED_SDK/SDKSettings.json \
  --unsigned-compiler LOCAL_MATCHED_UNSIGNED_COMPILER \
  --shared-cache AUTHORIZED_26C91_CACHE_DIRECTORY \
  --cache-record TRUSTED_CACHE_INVENTORY.json \
  --cache-record-sha256 INDEPENDENT_CACHE_RECORD_SHA256 \
  --llvm PINNED_LLVM21_PREFIX --out NEW_LOCAL_RESULTS
```

可信cache清单的格式只有已合法取得的精确系统成员：`build` 和 `root_code_sha256` 取上表的**真实**26C91身份，`files` 字典用 `dyld_shared_cache_arm64e` 主文件及正式头内声明的全部subcache文件名与各真实SHA256；由授权构建/系统输入的独立可信来源提供清单摘要，而非脚本为未知文件自动背书。输入必须为普通本地文件、无symlink/目录逃逸、无漏项/错版本。正式ABI程序使用同一已链接driver和真实shared cache、LLVM21.1.8；原测试解析类型/method/imports，结果留在本地，不上传cache或二进制。该命令仅静态读取验证，永不签名、安装、加载或接设备。

当前状态仍 **BLOCKED_MISSING_AUTHORIZED_TARGET_INPUTS**：只有人工构造格式的cache预检/拒绝测试10条，以及bundle的15条合成拒绝/内容合同通过，不能表示真实 driver-contract 通过。目标签名与合法系统启动、实体GPU/外围功能、六SKU、锁BL、dual system均另行判断；本轮明确不动安全机制。


公共目标叶对象部分已确定：固定 FC31个非GPU C primitives和先前9个GPU primitives确实编为arm64e，但还存在真实内核/框架依赖（外围叶对象收据列出全部未链接符号），不能把这些中间产物当作已链接driver、KDK/KC、系统包。目标编译路径必须使用上表正式真实输入；不借用另一设备的private数据。
