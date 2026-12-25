// SPDX-License-Identifier: BSD-2-Clause-Patent
// Adapted from chenyuhao0628/legion-y700-gen4-macos @ 0c58a093b16317806a316ee00e1ce1d38c12a14b,
// 05-power-charge-thermal.patch, PowerSourceMap.h and experiment 89 (TB322FC).
#pragma once
#include "BatteryWire.h"
#include "PowerValues.h"

namespace erhaipower {
// Use the same rounded capacity and current sign as mapPower(). A lingering
// charging status alone cannot select a port or establish direct charging.
inline bool y700ChargeActive(const PbmState &b, const ChargeView &view) {
    const auto *v = b.value;
    return view.enabled && !view.limitHeld &&
           pagani_bm_has(&b,PbmPresent) && v[PbmPresent] == 1 &&
           pagani_bm_has(&b,PbmStatus) && v[PbmStatus] == 1 &&
           pagani_bm_has(&b,PbmCapacity) && v[PbmCapacity] >= 0 &&
           (int64_t(v[PbmCapacity]) + 50) / 100 < 100 &&
           pagani_bm_has(&b,PbmCurrent) && v[PbmCurrent] != INT32_MIN && v[PbmCurrent] <= -1000;
}

// The fuel gauge can see direct charging while IBUS reports only the buck
// branch. This is an estimate, never a negotiated PDO, rating or measured IBUS.
inline bool y700DirectBranch(unsigned mv, uint64_t measuredMw, int64_t packMw) {
    return mv >= 7500 && measuredMw && packMw > 10000 && 2 * measuredMw < uint64_t(packMw);
}

inline uint64_t y700EstimatedInput(const PowerValues &p) {
    if (!p.valid || !p.online || !p.charging ||
        !y700DirectBranch(p.systemVoltageInMv, p.systemPowerInMw, p.batteryPowerMw)) return 0;
    return uint64_t(p.batteryPowerMw) + p.systemPowerInMw;
}
}
