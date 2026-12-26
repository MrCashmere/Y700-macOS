<!-- SPDX-License-Identifier: BSD-2-Clause-Patent -->
# Y700 camera source attribution

The local overlay preserves the [camera notices](../y700-macos/drivers/soc/camera/NOTICE.md), [camera license](../y700-macos/drivers/soc/camera/LICENSE) and [project license](../y700-macos/LICENSE). The patch and fixture adapt the Sm8750 camera pipeline originally from [Leo Zhang's UniXNU](https://github.com/lenzhang/UniXNU-xiaomipad8pro/tree/751a0a12a6169c1af1d1d9f3e2b7ae2a8bd004cb), copyright (c) 2026 Leo Zhang, and the Erhai camera driver and userland clients, copyright (c) 2026 yzddMr6 and contributors. Their notices and original per-file license tags remain in the staged source tree.

`EldenTables.h` and `EldenSensor.h` are [GPL-2.0-only](../y700-macos/LICENSES/GPL-2.0-only.txt). They use register tables and control and timing references from [h0cheung/tb322fc-linux-kernel at bf96c3d4048973298ede78487177c6f1b4f6bc0f](https://github.com/h0cheung/tb322fc-linux-kernel/tree/bf96c3d4048973298ede78487177c6f1b4f6bc0f), files `drivers/media/i2c/s5kjns.c`, `gc08a8.c`, `gt9764.c` and `drivers/regulator/wl2868c-regulator.c`. This adapter preserves register order and repeated writes, replaces Linux framework operations with the board bus and rail interface, and limits operation to one mode per sensor. The same revision’s [Elden board file](https://github.com/h0cheung/tb322fc-linux-kernel/blob/bf96c3d4048973298ede78487177c6f1b4f6bc0f/arch/arm64/boot/dts/qcom/sm8750-lenovo-elden.dts#L1558-L1676) was used for wiring facts, copyright (c) 2024 Qualcomm Innovation Center, Inc. and (c) 2025–2026 Pengyu Luo, BSD-3-Clause.

No Apple headers, proprietary calibration, or firmware are distributed in this directory. Source licenses for individual files do not confer redistribution rights for a kernel collection, OS image, or other combined binary.

## Optional calibrated camera

The calibrated CMIO landscape mapping and 15-frame sampling interval follow
[patch 07 at 83aa233d](https://github.com/chenyuhao0628/legion-y700-gen4-macos/blob/83aa233d03b0a86bd0238aac1eca308c4946f5bf/patches/v0.15.0-elden/07-haptics-camera-ota-ufs.patch).
The local implementation uses the existing panel-to-touch rotation report,
keeps focus scoring in the original sensor coordinates and resets temporal
history on orientation changes. The source attribution below also applies.

Origin: [chenyuhao0628/legion-y700-gen4-macos, 0c58a093b16317806a316ee00e1ce1d38c12a14b](https://github.com/chenyuhao0628/legion-y700-gen4-macos/blob/0c58a093b16317806a316ee00e1ce1d38c12a14b/patches/v0.15.0-elden/07-haptics-camera-ota-ufs.patch). Copyright (c) 2026 chenyuhao0628 and contributors. Portions derived from onepluspad-2pro-macos, copyright (c) 2026 yzddMr6 and contributors. All rights reserved. [BSD-2-Clause-Patent terms and disclaimer](../LICENSES/legion-y700-gen4-macos.txt).

The optional `calibrated/` overlay takes `ErhaiCameraAf.h` and `ErhaiCameraEepromCal.h` from the camera section of that patch. The local parser also rejects empty rear module headers and requires valid module headers before decoding calibration blocks. `EldenSharpness.h` uses the scalar focus metric from `ErhaiCameraIsp.h`. The ABI and ISP portions of `stream.patch` adapt the same source's selectors, AWB and shading code. The address, read granularity and lens limits refer to `EldenEeprom.h` and `Gt9764.h` in that patch. Changes to the staged `EldenSensor.h` retain its GPL-2.0-only terms. The adapters use the local session, bus, PMIC and frame lease implementations. All test EEPROM contents are generated in memory.
