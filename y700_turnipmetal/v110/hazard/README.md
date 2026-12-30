<!-- SPDX-License-Identifier: LicenseRef-MITNC-1.0 -->
# 已迁入的 HazardTable 借用查找：实际生成头的回归

上游 [c4e3848](https://github.com/yzddmr6/TurnipMetal/commit/c4e384803ec248868a5ab697decb841e5d7571be) 在命中缓存时将 `HazardTable::operator[](Memory *memory)` 的参数改为 `Memory *const &memory`。`find(Memory *)` 和存储条目仍保留原拥有引用路径。FC8 的 `1742d13b` 用户态 cohort **已经包含该改动**，不重复修改。

本门把旧 1.0.1 的完整公开头、实际由 formats gate 生成的 FC8 头及相同上游 `tests/hazards.cpp` 精确对账。在旧、新两版上运行原 12 个 C++ 参考场景，再各运行四线程共享 2048 个 Memory、32 轮不同插入序的独立 table 压测，每版 **1,884,172** 条断言。旧、新均通过，故不声称修正旧版数据错误。覆盖重排/扩容、命中和被另一 table 替换缓存、清空后的 serial、身份与计数，不在多个线程无锁修改同一表。另有实际生成头与其可变 manifest 同时改动的负例，精确公共 Git 对象校验仍拒绝。

```sh
ASAN_OPTIONS=detect_leaks=0 python3 -B y700_turnipmetal/v110/hazard/run.py \
  --graphics101 "$G101" --graphics110 "$G110" --fc8 "$OUT/fc8-user-driver" \
  --out /absolute/new/hazard-check
```

Linux C++20 ASan/UBSan 不等于 ARC 的 ObjC++ retain/release 指令或真 GPU 同步成本。原对象生命周期和 dispatch 依赖目标 runtime；本门使用 C++ Memory 对象/独立表，不测 ARC、GPU 性能、泄漏或实际帧率。未与设备通信。
