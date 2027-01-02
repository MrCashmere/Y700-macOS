// SPDX-License-Identifier: BSD-2-Clause-Patent
// Based on upstream 1.3.0 d9c11147: retry notification for a new queue head.
// Called only under the producer/send lock. The entry address is never dereferenced.
#pragma once
namespace y700v130 {
class QueueNotice {
    const void *last = nullptr;
public:
    void sent(bool accepted) { if (accepted) last = nullptr; }
    template<class Notify>
    bool ready(const void *head, Notify notify) {
        const bool changed = head && head != last;
        last = head;
        if (changed) notify();
        return changed;
    }
};
}
