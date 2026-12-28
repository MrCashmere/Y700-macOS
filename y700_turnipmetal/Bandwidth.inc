// SPDX-License-Identifier: LicenseRef-MITNC-1.0
#include "Bandwidth.h"
#include "Sm8750Bandwidth.h"
#ifdef Y700_TM100_SPLIT_VOTES
#include "v100/SplitScanout.h"
#endif

// Called only from sleepable mode-set and power workers. Serialize submission
// through settlement without taking a display or DP lock in the reverse order.
namespace y700bw {
static IOLock *guard;
static State current;
enum class Reason { publish, prepare, wake };
static void publish(const State &s) {
#ifdef Y700_TM100_SPLIT_VOTES
    v100::send(s, sm8750_bandwidth);
#else
    const auto vote = s.vote();
    sm8750_bandwidth(SM8750_BANDWIDTH_DISPLAY, vote.average, vote.peak);
#endif
}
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
    publish(current);
    const int status = reason == Reason::publish ? 0 : sm8750_bandwidth_settle();
    if (status && reason == Reason::prepare) {
        // No timing registers have been touched. Restore both clients in
        // the same critical section, including any prior uncertain latch.
        current = previous;
        publish(current);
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
