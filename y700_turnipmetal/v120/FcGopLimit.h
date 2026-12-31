// SPDX-License-Identifier: BSD-2-Clause-Patent
// Based on the two simultaneous interval limits of yzddMr6 v1.2.0; FC keeps its 600-frame firmware bound.
#pragma once
#include <stdint.h>
namespace y700v120 {
constexpr uint32_t gopFrames(uint32_t frames, uint32_t durationMs, uint32_t fps) {
    // The VT session uses 30 for an unspecified rate. Round the duration to nearest frame and
    // compare before narrowing: an out-of-range value must not quietly become a very short GOP.
    const uint64_t rate=fps?fps:30;
    uint64_t interval=frames;
    if (durationMs) {
        uint64_t d=(uint64_t(durationMs)*rate+500)/1000;
        if (!d) d=1;
        if (!interval || d<interval) interval=d;
    }
    if (!interval) interval=2*rate;
    return uint32_t((interval<600?interval:600)-1);  // HFI counts inter frames, not the following key.
}
}
