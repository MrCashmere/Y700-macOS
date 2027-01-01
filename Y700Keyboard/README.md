# Y700 Keyboard 1.3.1

用于 Y700 的独立 macOS 横屏浮动键盘。只接收自身面板上的点击，向当前应用发送标准按键，不读取其他应用的文字、剪贴板或全局按键。应用不需要网络。需要当前用户在 macOS「隐私与安全性 → 辅助功能」中允许 Y700 Keyboard 发送按键。

## 使用

- 测试机安装位置为全机可用的 `/Applications/Y700 Keyboard.app`。菜单栏只显示系统键盘图标，浮动面板保留 Y700 标识。应用使用当前登录用户的辅助功能授权，没有 Apple 私有权限。
- 横屏时点击文字输入框，再点按浮动键盘。拖动上方横条移动。右上角可以缩小、放大或收起。点击菜单栏的「显示横屏键盘」恢复。
- 「中 / 英」在 ABC 和简体拼音间切换。使用系统输入法选字。Shift、Control、Option 和 Command 对下一键有效，再按一次取消。⇪ 保持字母大写。删除键和方向键支持长按。
- 切到竖屏、选择「切回系统键盘」或选择「退出并恢复系统键盘」时，程序放回原生键盘的显示控制权。原生键盘本身未卸载，现有触屏驱动不变。
- 应用不设置开机自启。重新登录后从「应用程序」打开即可。若想移除，先从菜单栏退出，再移除程序并在辅助功能中撤销权限。

## 实现

1.3 在用户点击「中 / 英」后通过一个不接收鼠标、没有编辑器的临时面板刷新原输入框的输入法状态。1.3.1 首次切入简体拼音时还会短暂激活键盘并将焦点交还原应用。在此期间只暂存浮动面板自身被点按的最多四个键，若焦点未返回原应用则丢弃。不会读取目标应用的文本。普通按键仍使用系统键码。

仅横屏且授权成功时，程序通过同一应用的 `--panel-session` 子进程暂停当前图形会话的 org.erhai.osk 自动显示服务，使用与项目相同的 UniversalAccessCore 接口暂时关闭系统面板。仅当原先启用的系统面板已关闭且切换控制未开启时，才请求退出滞留的 Assistive Control 窗口进程。未修改或删除系统组件。

主界面不等待系统面板退出。切回竖屏或退出应用后，管道关闭，子进程恢复项目的自动显示服务。若独立键盘与控制子进程同时被强制结束，可在当前用户的终端运行 `launchctl kill SIGCONT gui/$(id -u)/org.erhai.osk`，再执行 `/opt/erhai/libexec/erhai-osk --once` 恢复原有自动显示逻辑。

使用独立的非激活 NSPanel，按键由 CoreGraphics 在当前用户会话发送给前台应用。没有辅助功能授权时，程序不发送按键。请勿给终端、osascript 或其他程序额外授权。

在已准备好依赖的 WSL 环境进入本目录，运行 `python3 build.py`。构建依赖 clang、llvm-nm 和 ld64.lld-18。AppKitMinimal.h 仅提供本程序所需的 arm64 接口声明。build.py 生成本地交叉链接所用的临时符号表，系统框架由目标机提供。仅面向当前 Y700 的 macOS 环境，不包含系统框架文件。

构建输出文件为 `Y700-Keyboard.zip`。仅在自己的设备上解压并签名。设置中的辅助功能权限与签名相关，更新后可能需要移除旧条目并重新授权。仓库只提供源代码。

## 窗口几何（独立主机验证）

借鉴供体 EldenKeyboard 在有限屏幕可用区域内约束面板尺寸的思路，
本项目继续使用自己的 63 键单面板和系统输入法，不引入供体的分体键盘、焦点探测或其他权限行为。
`geometry.h` 同时约束宽高，保持正常横屏尺寸不变；短而宽的工作区按高缩小。
若无法容纳 480 × 198 点的浮动键盘，则保留/归还原有键盘控制权，不显示残缺面板。
拖动过程中屏幕发生改变导致现有窗口超出边界时，先重新布局。

主机可复现测试（Linux/WSL，有 GCC 或 Clang）：

```sh
cc -std=c11 -O1 -Wall -Wextra -Werror -fsanitize=address,undefined -fno-sanitize-recover=all test_geometry.c -lm -o /tmp/y700-keyboard-geometry
ASAN_OPTIONS=detect_leaks=0:halt_on_error=1 UBSAN_OPTIONS=halt_on_error=1 /tmp/y700-keyboard-geometry
cc -std=c11 -O1 -Wall -Wextra -Werror test_keys.c -o /tmp/y700-keyboard-keys
/tmp/y700-keyboard-keys
```

这验证的是实际被 AppKit 调用的纯 C 几何函数和原键码表，
不是目标设备窗口或焦点的实机验证。新的实现不改变输入焦点交还、发送键码、
重复键或现有授权路径。
