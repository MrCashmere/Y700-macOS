<!-- SPDX-License-Identifier: BSD-2-Clause-Patent -->
# Y700 Gen 4 前后置摄像头

适配国行 TB322FC 的本地 E 基线。原厂持久日志记录的地址 0xac 和 0x62 含读写位。本目录使用七位地址。布线参考 [Elden 同机设备树](NOTICE.md)，上机前仍需复核实物版本。所有模拟和构建均可离线完成。

| 模组 | ID | GPIO SDA/SCL | RESET | MCLK | PHY | RAW10 |
|---|---|---|---|---|---|---|
| 后 S5KJNS QTech 0x56 | 0x38ee | 113/114 | 11 | 3，GPIO92 | 3，672 MHz | 4080×3072 GRBG |
| 前 GC08A8 Sunwin 0x31 | 0x08a8 | 117/118 | 7 | 4，GPIO93 | 4，336 MHz | 3264×2448 RGGB |

两路四线，MCLK 19.2 MHz。一次只允许一个传感器工作。沿用开漏 GPIO 软件 I²C，前后分总线。WL2868C 的使能脚是 GPIO126，0x2f 事务经 [panel.cpp](../y700_peripherals/panel.cpp) 中的 `y700_camera_pmic` 与背光共用 SE10 锁。禁用写入未知 PMIC 和接管已使能 LDO。保留共享 RPMh 投票、DMA 隔离、越界哨兵、异常缓冲隔离、进程专属租约和休眠仲裁。

## 构建与核验

在本目录执行 `bash test.sh`。它使用主机 SDK 和临时源码树，运行 20 组传感器、11 组接收链和故障测试、单次对焦扫描、上游只读检查和 ISP 测试，并检查 arm64e 对象、PAC、虚表、栈占用、CMIO 双设备和签名授权。模拟使用上游总线与 MMIO 模型，无法实测电压、时钟、物理时序或图像。

`bash build.sh /绝对路径/新目录` 生成 `native-kexts`、`install` 和含补丁的 `src`。离线复核可执行 `../../bin/python3 audit.py /绝对路径/新目录`。以 [整合脚本](../y700_peripherals/additions.py) 的方式链接 Sm8750Camera、Sm8750Gpu 和 ErhaiBacklight，使用 [项目映像脚本](../y700_peripherals/project.py) 替换 E 中 /opt/erhai 下的程序、签名与信任缓存。保留 E 原有的 /System/Library/LaunchDaemons/org.erhai.camera.extension.plist，避免安装指向 /usr/local 的另一份 plist。驱动由 IOPlatformExpertDevice 匹配，`sm8750-camera` 是线程名。

## 实机验收边界

1. 验证共享背光、GPIO 和待机电流。按前置、后置顺序分别确认 ID、MCLK、CSIPHY、CSID 和 TFE 中断与真实帧。CLI 的 `--probe` 会实际开两颗摄像头取帧。
2. 检查后置 RAW10 每行 5100 或 5104 字节，前置 4080 字节。确认无 SMMU 故障和 DMA 隔离。用色卡确认 Bayer、旋转、镜像、曝光和白平衡。后置 GT9764 仅在启动后做一次 5 点中心对比度扫描，尚无 EEPROM 标定或连续追焦。
3. 验证 CoreMediaIO 两个设备轮流预览、并发互斥、关闭后重新打开、进程退出和睡眠恢复。30 fps 是标称模式，还需测量交付帧率。后置只启用 4080×3072 模式。此处未连接设备，也未声称已通过实机验收。

参见 [来源与许可](NOTICE.md)。
