// SPDX-License-Identifier: LicenseRef-MITNC-1.0
#pragma once
#include <stdint.h>

// The serialized SPI worker is the only writer. Odd means a report is
// still being dispatched, even means the last dispatch returned. No HID
// payloads, coordinates, keycodes or device identifiers cross this boundary.
extern "C" unsigned y700_touch_phase;
namespace y700 {
struct TouchDispatch {
    TouchDispatch() { __atomic_add_fetch(&y700_touch_phase,1u,__ATOMIC_RELAXED); }
    ~TouchDispatch() { __atomic_add_fetch(&y700_touch_phase,1u,__ATOMIC_RELAXED); }
    TouchDispatch(const TouchDispatch &)=delete;
    TouchDispatch &operator=(const TouchDispatch &)=delete;
};

struct DockTrace {
    unsigned previous, bucket;
    void begin() {
        previous=__atomic_load_n(&y700_touch_phase,__ATOMIC_RELAXED);
        bucket=0;
    }
    // Reuse the host's existing tick. Never poll the touch bus or catch up
    // skipped samples after sleep. Emit at most 24 summaries in two minutes.
    bool sample(uint64_t elapsed,unsigned &progress,unsigned &busy) {
        if (elapsed>120000 || elapsed/5000<=bucket) return false;
        bucket=unsigned(elapsed/5000);
        unsigned current=__atomic_load_n(&y700_touch_phase,__ATOMIC_RELAXED);
        progress=current!=previous;
        busy=current&1;
        previous=current;
        return true;
    }
};
}
