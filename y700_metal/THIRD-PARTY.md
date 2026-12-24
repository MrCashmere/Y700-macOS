## OP1 上游与许可

- 主驱动来自 [BapiGso/NativeMetal 的 feat/a830 分支](https://github.com/BapiGso/NativeMetal/tree/1051572d4bfa74392c88fd4aa8f4db662156150e)，提交 `1051572d4bfa74392c88fd4aa8f4db662156150e`，Git 树 `12947f04248bdfee3da5d79f1e3e1ad3878f2405`。保留 UniXNU 的 BSD-2-Clause-Patent 许可、Mesa 寄存器头及各文件原始声明。
- 窗口合成器双平面转色来自 [deanu/NativeMetal-A830 的 79a78a9](https://github.com/deanu/NativeMetal-A830/commit/79a78a9dbb47d3addc20ba3a8b2ee73a45694ce2)。原 Objective-C++ 文件标注 MIT。OP1 提取并适配为 A830YCbCr.inc，转色着色器头文件 nm_ycbcr_2p_metallib.h 原样保留，SHA-256 为 `c6b31a7107ef2decae40405065158af201017149baffb2953d38b6cd815144df`。该文件为上游随源码提供的预编译 AIR，未从 MSL 重建。
- Mesa 编译器静态库来自 `85fda3b36405bcaea8bffc64aa4f2651dc90770d` 及工作区的四份 Mesa 补丁。沿用 [Xran66 的 Y700 构建工具](https://github.com/Xran66/Y700-macOS/tree/294c140a861aa4d09e6a4e0fb2c5a7c3ba032fef/native-metal/tools) 和本机工具链。继承的本地测试与打包工具保留文件头与 LicenseRef-MITNC-1.0 条款。第三方源码沿用原许可。

### MIT License

Attribution for the YCbCr port — deanu, NativeMetal-A830, 2026.
Permission is hereby granted, free of charge, to any person obtaining a
copy of this software and associated documentation files (the "Software"),
to deal in the Software without restriction, including without limitation
the rights to use, copy, modify, merge, publish, distribute, sublicense,
and/or sell copies of the Software, and to permit persons to whom the
Software is furnished to do so, subject to the following conditions:

The above copyright notice and this permission notice shall be included in
all copies or substantial portions of the Software.

THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND, EXPRESS OR
IMPLIED, INCLUDING BUT NOT LIMITED TO THE WARRANTIES OF MERCHANTABILITY,
FITNESS FOR A PARTICULAR PURPOSE AND NONINFRINGEMENT. IN NO EVENT SHALL THE
AUTHORS OR COPYRIGHT HOLDERS BE LIABLE FOR ANY CLAIM, DAMAGES OR OTHER
LIABILITY, WHETHER IN AN ACTION OF CONTRACT, TORT OR OTHERWISE, ARISING
FROM, OUT OF OR IN CONNECTION WITH THE SOFTWARE OR THE USE OR OTHER
DEALINGS IN THE SOFTWARE.
