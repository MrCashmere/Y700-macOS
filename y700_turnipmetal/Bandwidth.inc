// SPDX-License-Identifier: LicenseRef-MITNC-1.0
#include "Bandwidth.h"
#include "Sm8750Bandwidth.h"

// Called only from sleepable mode-set and power workers. Serialize submission
// through settlement without taking a display or DP lock in the reverse order.
namespace y700bw {
static IOLock *guard;
static State current;
enum class Reason { publish, prepare, wake };
template<class Update>
static bool submit(Update change, Reason reason) {
    IOLock *lock = __atomic_load_n(&guard, __ATOMIC_ACQUIRE);
    if (!lock) {
        IOLock *fresh = IOLockAlloc();
        if (!fresh) return false;
        if (__atomic_compare_exchange_n(&guard, &lock, fresh, false, __ATOMIC_ACQ_REL, __ATOMIC_ACQUIRE))
            lock = fresh;
        else IOLockFree(fresh);
    }
    IOLockLock(lock);
    const State previous = current;
    change(current);
    const auto v = current.vote();
    sm8750_bandwidth(SM8750_BANDWIDTH_DISPLAY, v.average, v.peak);
    const int status = reason == Reason::publish ? 0 : sm8750_bandwidth_settle();
    if (status && reason == Reason::prepare) {
        // No timing registers have been touched. Restore both clients in
        // the same critical section, including any prior uncertain latch.
        current = previous;
        const auto old = previous.vote();
        sm8750_bandwidth(SM8750_BANDWIDTH_DISPLAY, old.average, old.peak);
    }
    IOLockUnlock(lock);
    if (status) IOLog("Y700 TM03 bandwidth: RPMh status %d, avg %u peak %u\n", status, v.average, v.peak);
    return !status;
}
}
extern "C" bool y700_bw_mode(uint32_t lines, uint32_t hz, bool confirmed) {
    return y700bw::submit([=](auto &s){ s.mode(lines,hz,confirmed); },
                          confirmed ? y700bw::Reason::publish : y700bw::Reason::prepare);
}
extern "C" void y700_bw_abort_mode() {
    // Only before the first timing store. Preserve the current DP request
    // and any higher floor retained for an earlier unconfirmed switch.
    y700bw::submit([](auto &s){ s.abortMode(); }, y700bw::Reason::publish);
}
extern "C" bool y700_bw_dp(uint32_t width, uint32_t lines, uint32_t hz) {
    if (width && (width > 3840 || !lines || lines > 8192 || !hz || hz > 240)) return false;
    return y700bw::submit([=](auto &s){ s.dp = y700bw::scanout(width,lines,hz); },
                          width ? y700bw::Reason::prepare : y700bw::Reason::publish);
}
extern "C" bool y700_bw_sleep(bool stopped) {
    // Keep the wake request live for the RPMh worker even on a failed settlement.
    return y700bw::submit([=](auto &s){ s.sleeping = stopped; },
                          stopped ? y700bw::Reason::publish : y700bw::Reason::wake);
}
