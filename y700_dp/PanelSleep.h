// SPDX-License-Identifier: BSD-2-Clause-Patent
// Follow the panel as in chenyuhao0628/legion-y700-gen4-macos 0c58a09 patch 06.
#pragma once
#include <Y700Dp.h>

namespace y700dp {
// Protected by the service lock. The callback only queues work. The worker
// uses the existing HPD-low path to drain video and keep a D/F hub running.
struct PanelSleep {
    bool dark = false;
    bool update(bool off, Reports &reports, Retry &retry, uint32_t &epoch) {
        if (dark == off) return false;
        dark = off;
        reports.reset = true;
        reports.irq = false;
        retry.clear();
        __atomic_add_fetch(&epoch, 1u, __ATOMIC_RELEASE);
        return true;
    }
    Reports snapshot(Reports current) const {
        if (dark) {
            current.port.hpd = false;
            current.irq = false;
        }
        return current;
    }
};
}
