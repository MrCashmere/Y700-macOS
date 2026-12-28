// SPDX-License-Identifier: LicenseRef-MITNC-1.0
#pragma once
#include "../Bandwidth.h"
#include "Sm8750Bandwidth.h"

// 1.0 provider sums averages but MAXes per-channel peaks. Splitting the old
// combined peak in half would under-vote simultaneous panel+DP scanout.
namespace y700bw::v100 {
static_assert(SM8750_BANDWIDTH_DISPLAY == 0 && SM8750_BANDWIDTH_EXTERNAL == 1 &&
              SM8750_BANDWIDTH_STORAGE == 2 && SM8750_BANDWIDTH_CPU0 == 3 &&
              SM8750_BANDWIDTH_CPU1 == 4 && SM8750_BANDWIDTH_USERS == 5);
struct Split { Vote internal, external; };
constexpr Split split(const State &s) {
    const auto peak = s.vote().peak;
    const auto p = s.sleeping ? 0u : s.panel;
    return {{p, p ? peak : 0}, {s.dp, s.dp ? peak : 0}};
}
template<class Sink>
inline void send(const State &s, Sink write) {
    const auto pair = split(s);
    // Raise the active peer before dropping the other. A single board
    // transaction changes one scanout only. The other clients own their slots.
    if (pair.internal.average)
        write(SM8750_BANDWIDTH_DISPLAY, pair.internal.average, pair.internal.peak);
    write(SM8750_BANDWIDTH_EXTERNAL, pair.external.average, pair.external.peak);
    if (!pair.internal.average)
        write(SM8750_BANDWIDTH_DISPLAY, 0, 0);
}
}
