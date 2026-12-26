// SPDX-License-Identifier: LicenseRef-MITNC-1.0
#pragma once
#include <stdint.h>

// Both scanouts share ONE SM8750_BANDWIDTH_DISPLAY client. Width is the
// complete raster, even with two VIGs, split mixers or downstream DSC.
namespace y700bw {
struct Vote { uint32_t average, peak; };
constexpr uint32_t maxRate(uint32_t a, uint32_t b) { return a > b ? a : b; }
constexpr uint32_t scanout(uint32_t w, uint32_t lines, uint32_t hz) {
    // Conservative 4 B/px and the upstream 20% margin. Never assume a UBWC ratio.
    return uint32_t((uint64_t(w) * lines * hz * 48 + 9999) / 10000);
}
constexpr uint32_t maximum = scanout(1904, 3120, 165);
struct State {
    uint32_t panel = maximum, dp = 0;
    bool sleeping = false;
    // One panel transaction at a time under the flip lock. A DP update
    // may still land between a successful prepare and its final checks.
    uint32_t beforeMode = 0;
    constexpr Vote vote() const {
        uint32_t total = (sleeping ? 0 : panel) + dp;
        // 800 MB/s minimum per channel, or both concurrent rasters over four channels.
        return {total, total ? maxRate(800000, (total+3)/4) : 0};
    }
    void mode(uint32_t total, uint32_t hz, bool confirmed) {
        const auto next = scanout(1904, total, hz);
        beforeMode = confirmed ? 0 : panel;
        panel = confirmed ? next : maxRate(panel, next);
    }
    void abortMode() {
        if (beforeMode) panel = beforeMode;
        beforeMode = 0;
    }
};
}
extern "C" bool y700_bw_mode(uint32_t lines, uint32_t hz, bool confirmed);
extern "C" void y700_bw_abort_mode();
extern "C" bool y700_bw_dp(uint32_t width, uint32_t lines, uint32_t hz);
extern "C" bool y700_bw_sleep(bool stopped);
