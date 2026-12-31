# UniToolKit 1.2.0 发行前精确主线核验

固定主线：`cf005115a2d38e364fbd815438f20564612f3bd7`，Git tree `cf7c52da46398a697fd7052ad3607cf4e6cb4bbe`。

- [500轮完整源码门](https://github.com/MrCashmere/Y700-macOS/actions/runs/52938616396)、[旧Linux/HiDPI及双平台工具测试](https://github.com/MrCashmere/Y700-macOS/actions/runs/52938616078)、[蓝牙门](https://github.com/MrCashmere/Y700-macOS/actions/runs/52938615991) 三条正式任务精确绑定主线，全部成功。
- R511–R1010 共500个独立场景与每份日志摘要逐一复核；蓝牙217场景7722检查、候选0差异，HiDPI 15,667,200像素与11份日志，Gunyah 35主机项，实际FC GPU源级编译与18条主机环轨迹保持。旧Linux 21正常、3预期拒绝。原生实现的 hosted LSan 保持开启。
- Linux 与原生 Windows x64 工具各60项通过，Windows使用同一 Linux ZIP，解包版本及默认 TM120/1.2.0 状态通过。16个ZIP成员、源码和许可逐个匹配精确Git对象，外部四文件与独立本地重建字节相同。
- 归档：UniToolKit-1.2.0.zip，88,937字节，SHA256 `585cf6a0261afc075f5188e790a044961bd758f9a0cf018231b0898d64a35f8b`。主线源码与工具均1.2.0，既有历史安装候选0.17.1/TM03/26C62保持独立。
- 本次只发布独立工具源码。完整来源、工件编号及逐轮日志摘要见同目录 HOSTED_RELEASE_120.json，用户可沿链接取得原始正式收据。上一轮历史证据保留。

该审计分支只执行明确的一次性工具发行；没有将写入权限工作流加入主线，没有连接或写入设备。
