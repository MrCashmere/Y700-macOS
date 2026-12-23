// SPDX-License-Identifier: LicenseRef-MITNC-1.0
#pragma once
#include "performance.hpp"

namespace perf {
// The original controller writes one of four ceilings, intersected with the
// thermal limit. A partial or unrecognised starting tuple is not ours to take.
inline bool legacyLimits(Caps observed) {
    for (Level base : {Interactive, Sustained, Background, Still}) {
        if (observed == limits[base]) return true;
        for (Level heat : {Warm, Hot}) {
            Caps c = limits[base];
            for (unsigned i = 0; i < 3; ++i) c[i] = std::min(c[i], limits[heat][i]);
            if (observed == c) return true;
        }
    }
    return false;
}

// The old job exits cooperatively and restores its caps before dropping its
// executable lock. Neither controller may write while the other holds it.
template<class Legacy, class IO, class Run>
int transfer(Legacy &old, IO &io, Run run) {
    Controller<IO> ctl(io);
    if (!old.verifiedRunning() || !ctl.start() || !legacyLimits(ctl.initial) ||
        !old.requestStop()) return 2;
    if (!old.acquire()) return 3;
    int rc = 4;
    if (old.sameFiles() && ctl.start() && ctl.initial == Caps{}) {
        rc = run(ctl);
        if (!ctl.restore()) rc = 5;
    }
    // Never restart a writer on top of another writer's or unknown caps.
    bool restart = old.sameFiles() && ctl.start() && ctl.initial == Caps{};
    old.release();
    if (restart && !old.resume()) return 6;
    return rc;
}

struct Governor {
    soc::Policy policy;
    soc::Feedback feedback;
    template<class Meter>
    soc::Result next(soc::Sample sample, const Meter &power, double seconds) {
        // Missing per-core counters must not take away V2 support for
        // systems where host_processor_info omits an offline core.
        if (!(sample.peak >= 0 && sample.peak <= 100)) {
            sample.peak = 0;
            sample.screen = false;
        }
        auto out = policy.step(sample, power, seconds);
        if (!out.usable && sample.valid() && std::isfinite(seconds) && seconds >= 0) {
            // The first tick after sleep cannot reuse a burst or a high
            // power window. Apply ordinary V2, keeping thermal hysteresis.
            out.balanced = out.candidate = policy.ref.step(sample.r, {});
            out.usable = true;
        }
        return out;
    }
};
}
