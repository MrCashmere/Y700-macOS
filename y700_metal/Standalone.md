# Y700 四代 TB322FC · H v0.14.8 · OP1 独立验收

在原版 H 上，把整个目录解压到普通用户目录并保留可执行权限。此包不含 EFI、校准数据或安装程序。插件只载入测试进程。不要复制到系统插件目录。未经 Y700 实机验证，GPU 测试仍可能导致桌面卡顿、黑屏或系统重启。先保存工作并保留可恢复的原版 H。

以下命令请在解压后的目录里逐项执行，每项成功后再继续。前两项在本机检查文件和探针，第三项只加载插件。设备初始化通过后才可以运行最后一项 GPU 负载。

```sh
shasum -a 256 -c SHA256SUMS
sh run.sh selftest
sh run.sh load
sh run.sh device
sh run.sh all
```

可将 `all` 改为 `blit`、`compute`、`render`、`compose`、`surface`、`color` 或 `bc7` 单测。遇到加载策略拒绝、设备不符、像素错误、超时或 GPU 异常恢复时请停止，保留输出和系统日志，不要尝试系统替换。若原版 H 不允许载入这个临时签名的插件，加载测试也可能失败。

`color` 以合成色条检查 8 位和 10 位转色。即使全部通过，仍需单独验证 WindowServer 的实际双平面图像交接、壁纸、视频、应用重绘和睡眠唤醒。上游信息和许可证见 THIRD-PARTY.md、NOTICES.md 与 LicenseRef-MITNC-1.0.txt。
