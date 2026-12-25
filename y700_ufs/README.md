<!-- SPDX-License-Identifier: BSD-2-Clause-Patent -->
# TB322FC UFS WriteBooster 离线候选

[构建脚本](write_booster.py)在临时目录复制本地 NativeUfs，应用[查询与恢复补丁](wb.patch)。保留原有分区、数据写入、UNMAP 和 CPU QoS 路径。没有引入上游的 ESP 写租约、分区变更或 OTA。只有 [`lab.py --ports`](../y700_turnipmetal/PORTS.md) 会在复现 I 内核后将候选对象接入试链接。

## 运行条件

| `native-ufs-wb` | 行为 |
| --- | --- |
| 未指定、0、无效值 | 关闭，不发出 WriteBooster 查询 |
| 2 | 仅探测设备描述符、健康属性和运行标志，不设置标志 |
| 1 | 仅持久写入构建且中断及恢复任务可用时，检查资格、补齐标志并回读 |

无中断的轮询模式关闭上述功能。试链接不设置启动参数。[资格检查](WriteBooster.h)要求设备支持共享缓冲、保留用户容量、分配量非零，寿命估计为 1–10，可用量为 0–10，当前分配不超过描述符声明。只允许新增三个运行时 SET FLAG，顺序为 `0x0e`、`0x10`、`0x0f`。不写描述符，不修改容量。原有复位流程仍可设置 `fDeviceInit`。

[恢复逻辑](HostWriteBooster.inc)在睡眠唤醒、普通队列重新开放之前复核已启用的标志。主机复位后用中断模式的普通槽位异步复核，让已有等待者先运行。队列满或暂停时，释放槽位或解除暂停会重新调度。保留复位专用槽，不在槽锁内发查询。停止时等待工作任务退出。IORegistry 的 `UfsWbSummary`、`UfsWbLastError` 和 `UfsWbResume*` 用于诊断。

如果复位发生在配置开始到驱动发布之间，先记录事件，停止用旧读数发起后续 SET。只有已经通过描述符和初次健康检查的设备，才可能在分区发现结束并注册服务后调度复核。启动时已有请求在途的情况仍需实机确认。

主机复位后即使三个标志全为 1，也要重新确认健康属性和实际分配量。只有未发生复位、已验证且标志未变的普通唤醒可以只读三次标志。恢复检查中的复位通知与检查状态共用一个原子变量，最多连续检查两轮。第二轮仍被复位打断时，状态改为 `unverified`，清除旧掩码，等后续唤醒或复位再尝试。`UfsWbFlagsSetCount` 累计启动和恢复时设备接受的 SET FLAG 请求，结果仍以回读为准。

## 复验

在仓库根目录使用 Python 3.11+ 和支持 ASan / UBSan 的 C++17 编译器。第二条还需要本地 macOS SDK 的内核头。

```sh
python3 -B y700_ufs/write_booster.py
python3 -B y700_ufs/write_booster.py --kernel
```

脚本运行原有八项 UFS 检查，分别在允许和禁止数据写入的配置下运行[查询模型](tests/write_booster.cpp)与[工作任务模型](tests/worker.inc)。测试覆盖短响应、长度不一致、标志白名单、健康异常、满队列、争用、取消休眠、复位与停止。试链接还会比较原对象与候选的导出符号和认证重定位。尚未在平板上验证设备描述符、写入性能、掉电或休眠恢复。

恢复模型遍历全部 8 种初始标志组合，在每条请求及首次状态提交后分别插入复位，共 84 个时点。另用两个线程让 20,000 次通知与状态提交竞争。每次通知要么交由当前检查处理，要么返回给调用方调度，两个分支的次数会随调度变化。测试在线程间传递通知，未模拟内核中断时延或真实 DMA。

来源为 [Legion 补丁 07](https://github.com/chenyuhao0628/legion-y700-gen4-macos/blob/0c58a093b16317806a316ee00e1ce1d38c12a14b/patches/v0.15.0-elden/07-haptics-camera-ota-ufs.patch) 的 UFS 子集及其引用的 ShengUfs。参见[来源说明](../NOTICE)和[原 UFS 许可](../y700-macos/drivers/soc/ufs/LICENSE)。
