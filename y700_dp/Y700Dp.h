// SPDX-License-Identifier: BSD-2-Clause-Patent
#pragma once
#include "DpExt.h"
#include "DpPort.h"
#include "DpExternalModes.h"

extern "C" int y700_dp_acquire(unsigned orientation, unsigned lanes);
extern "C" int y700_dp_current(void);
extern "C" void y700_dp_release(void);

namespace y700dp {
using namespace sm8750dp;
inline bool route(const PortState &p) {
    const auto plan = plugPlan(p);
    return p.seen && p.attached && p.dp && p.hpd && p.svid == kSvidDp && plan.drive &&
           p.mux == (plan.lanes == 4 ? kMuxDp4 : kMuxUsb3Dp);
}
// Only accept the exact timing that IOMFB will advertise. A 4K-preferred sink
// can still carry 1080p60 in its CTA extension or detailed descriptors.
constexpr bool supports(const DpExternalTiming &m) {
    constexpr auto t = erhaidpext::kTimings[0];
    return m.pixelHz == t.pixelHz &&
           m.horizontal == DpExternalAxis{2200, t.width, t.hsync, t.hbp, t.hfp, true} &&
           m.vertical == DpExternalAxis{1125, t.height, t.vsync, t.vbp, t.vfp, true};
}
inline const DpExternalTiming *select(const DpExternalModes &modes) {
    if (modes.count > DpExternalModes::kMaxModes) return nullptr;
    for (size_t i = 0; i < modes.count; ++i)
        if (supports(modes.modes[i])) return &modes.modes[i];
    return nullptr;
}
struct Lease {
    unsigned orientation = 0, lanes = 0;
    bool current(const PortState &p) const {
        return lanes && route(p) && p.orientation == orientation &&
               plugPlan(p).lanes == lanes && y700_dp_current() == 1;
    }
    bool acquire(const PortState &p) {
        if (lanes || !route(p)) return false;
        const auto n = plugPlan(p).lanes;
        if (y700_dp_acquire(p.orientation, n) != 1) return false;
        orientation = p.orientation;
        lanes = n;
        return true;
    }
    void release() {
        if (lanes) y700_dp_release();
        lanes = 0;
    }
};
} // namespace y700dp
