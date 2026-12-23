// SPDX-License-Identifier: LicenseRef-MITNC-1.0
#pragma once
#include <Sm8750AdspContract.h>
#include "DpExt.h"
#include "DpPort.h"
#include "DpExternalModes.h"

extern "C" int y700_dp_snapshot(Sm8750PortEvent *out);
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
// Registration races the GLINK receive thread. Replay only if the snapshot
// is newer than every valid port-0 report already observed, including detach.
struct Reports {
    PortState port{};
    uint32_t sequence = 0;
    bool reset = false, irq = false;
    bool accept(const Sm8750PortEvent *raw) {
        if (!raw || raw->length != kNotifyBytes) return false;
        const auto e = decodePortEvent(raw->data, raw->length);
        const uint32_t delta = raw->sequence - sequence;
        if (!e.valid || e.port != 0 || (port.seen && (!delta || delta >= 0x80000000u)))
            return false;
        sequence = raw->sequence;
        const auto step = portStep(port, e);
        if (!route(port) || (step.changes & (kChOrientation | kChPin | kChMux))) {
            reset = true;
            irq = false;
        }
        irq |= e.dp && e.hpd && e.irq;
        return true;
    }
};

// The IOMFB polls at 500 ms. Retry a busy switch, a sink still waking, or
// a transient AUX failure after 0.5, 1, 2 and 4 seconds. No extra idle timer.
struct Retry {
    unsigned attempts = 0, ticks = 0;
    void clear() { attempts = ticks = 0; }
    void arm() {
        if (attempts < 4) ticks = 1u << attempts++;
    }
    bool tick() { return ticks && !--ticks; }
};

template<class Join, class Sleep>
bool joinParent(Join join, Sleep sleep) {
    // DWC3 publishes itself before joining the power plane.
    for (unsigned i = 0; i < 10; ++i) {
        if (join()) return true;
        if (i != 9) sleep(20);
    }
    return false;
}

// A fixed 1080p framebuffer can also scan the EDID's 59.94 Hz or reduced
// blanking timings. Carry that precise pixel clock and porch layout to MSA,
// TU and INTF0, while retaining the nominal 60 Hz WindowServer mode.
constexpr bool supports(const DpExternalTiming &m) {
    const auto &h = m.horizontal, &v = m.vertical;
    if (h.active != erhaidpext::kWidth || v.active != erhaidpext::kHeight ||
        !h.syncWidth || !v.syncWidth || !h.frontPorch || !v.frontPorch ||
        h.total != h.active + h.syncWidth + h.backPorch + h.frontPorch ||
        v.total != v.active + v.syncWidth + v.backPorch + v.frontPorch ||
        m.pixelHz > 185000000u || m.pixelHz % 1000) return false;
    const uint64_t total = uint64_t(h.total) * v.total;
    const uint64_t hz100 = uint64_t(m.pixelHz) * 100;
    return hz100 >= total * 5950 && hz100 < total * 6050;
}
inline const DpExternalTiming *select(const DpExternalModes &modes) {
    if (modes.count > DpExternalModes::kMaxModes) return nullptr;
    const DpExternalTiming *matched = nullptr;
    for (size_t i = 0; i < modes.count; ++i) {
        const auto &m = modes.modes[i];
        if (!supports(m)) continue;
        if (m.pixelHz == 148500000 && m.horizontal.total == 2200 && m.vertical.total == 1125)
            return &m;
        if (!matched) matched = &m;
    }
    return matched;
}
// Limit the EDID to our raster before the generic table's 16-mode cap.
inline void filterModes(EdidInfo &edid) {
    if (edid.modeCount > EdidInfo::kMaxModes) { edid.modeCount = 0; return; }
    size_t kept = 0;
    for (size_t i = 0; i < edid.modeCount; ++i) {
        const auto &t = edid.modes[i].timing;
        if (t.hActive == erhaidpext::kWidth && t.vActive == erhaidpext::kHeight)
            edid.modes[kept++] = edid.modes[i];
    }
    edid.modeCount = kept;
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
