// SPDX-License-Identifier: BSD-2-Clause-Patent
#pragma once
#include "SleepScanout.h"

namespace sm8750dpu::y700 {
// Owned by the platform sleep/wake actions. The refresh worker only reads
// blocked while holding the flip transaction lock, never the other fields.
struct Cycle {
    bool blocked = false;
    bool unsafe = false;
    bool undoIrqs = false;
    unsigned rebuilds = 0;
    unsigned cancellations = 0;
    unsigned refused = 0;

    bool paused() const { return __atomic_load_n(&blocked, __ATOMIC_ACQUIRE); }
    void pause(bool value) { __atomic_store_n(&blocked, value, __ATOMIC_RELEASE); }
    bool dualStop(const sleep_scanout::State &st) const {
        return st.stopped && st.stoppedMask == 3 && !unsafe;
    }
    bool cancel(unsigned state, const sleep_scanout::State &st, bool off, unsigned depth, bool failed) const {
        return unsafe || (state == 3 && (!dualStop(st) || !off || depth != 3 || failed));
    }
    // A failed power-off can leave either link unpowered. A clock read
    // alone cannot prove that undo succeeded.
    void undo(bool ok, bool restoredMdss = false) {
        if (!ok) unsafe = true;
        undoIrqs = ok && restoredMdss;
    }
    bool finish(bool powered, bool rebuilt, bool running, unsigned mask) {
        if (!powered || !running || (rebuilt && mask != 3)) unsafe = true;
        if (!unsafe && rebuilt) ++rebuilds;
        return !unsafe;
    }
};
} // namespace sm8750dpu::y700
