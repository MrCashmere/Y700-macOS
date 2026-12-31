// SPDX-License-Identifier: LicenseRef-MITNC-1.1
// FC candidate policy, shared by the staged service and portable contract tests.
// Callers serialize with the resource manager's state lock. No physical addresses here.
#pragma once
#include <stdint.h>
#include "GunyahAbi.h"
#include "Sm8750GunyahClient.h"
namespace fcvirt {
constexpr uint64_t unit = SM8750_GUNYAH_CHUNK, vram = 1536ull << 20;
// Before WindowServer reservation; excluding all other board/firmware carveouts.
// hostFloor is additional host working memory, not another GPU reservation.
constexpr uint64_t limit(uint64_t managed, uint64_t hostFloor, uint64_t approved) {
    if (!approved || managed < vram || managed - vram < hostFloor) return 0;
    const uint64_t available = managed - vram - hostFloor;
    return (available < approved ? available : approved) / unit * unit;
}
struct Ledger {
    uint64_t active = 0, quarantined = 0;
    bool charge(uint64_t cap, uint64_t size, uint64_t &ticket) {
        if (ticket || !size || size % unit || quarantined > cap ||
            active > cap - quarantined || size > cap - quarantined - active) return false;
        active += size; ticket = size; return true;
    }
    // An unconfirmed reclaim does not make a page available to another guest.
    bool finish(uint64_t &ticket, bool confirmed) {
        if (!ticket || ticket > active) return false;
        active -= ticket;
        if (!confirmed) quarantined += ticket;
        ticket = 0;
        return true;
    }
};
// No FC runtime budget, guest execution, or physical target evidence exists yet.
constexpr uint64_t approvedFcBudget = limit(0, 0, 0);
inline bool mapIo(uint64_t state, uint64_t gpa, uint64_t width, uint64_t value, Sm8750GunyahEvent &out) {
    if ((state != gunyah::kMmioRead && state != gunyah::kMmioWrite) ||
        (width != 1 && width != 2 && width != 4 && width != 8) || gpa > UINT64_MAX - (width - 1)) return false;
    out = {uint64_t(state == gunyah::kMmioRead ? kSm8750GunyahEventRead : kSm8750GunyahEventWrite), gpa, width,
           state == gunyah::kMmioWrite ? value : 0};
    return true;
}
} // namespace fcvirt
