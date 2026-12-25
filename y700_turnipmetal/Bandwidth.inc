// SPDX-License-Identifier: LicenseRef-MITNC-1.0
#include "Bandwidth.h"
#include "Sm8750Bandwidth.h"

// Called only from sleepable mode-set and power workers. Serialize submission
// through settlement without taking a display or DP lock in the reverse order.
namespace y700bw {
static IOLock *guard;
static State current;
template<class Update>
static bool submit(Update change, bool settle) {
    IOLock *lock = __atomic_load_n(&guard, __ATOMIC_ACQUIRE);
    if (!lock) {
        IOLock *fresh = IOLockAlloc();
        if (!fresh) return false;
        if (__atomic_compare_exchange_n(&guard, &lock, fresh, false, __ATOMIC_ACQ_REL, __ATOMIC_ACQUIRE))
            lock = fresh;
        else IOLockFree(fresh);
    }
    IOLockLock(lock);
    change(current);
    const auto v = current.vote();
    sm8750_bandwidth(SM8750_BANDWIDTH_DISPLAY, v.average, v.peak);
    int status = settle ? sm8750_bandwidth_settle() : 0;
    IOLockUnlock(lock);
    if (status) IOLog("Y700 TM03 bandwidth: RPMh status %d, avg %u peak %u\n", status, v.average, v.peak);
    return !status;
}
}
extern "C" bool y700_bw_mode(uint32_t lines, uint32_t hz, bool confirmed) {
    return y700bw::submit([=](auto &s){ s.mode(lines,hz,confirmed); }, !confirmed);
}
extern "C" bool y700_bw_dp(uint32_t width, uint32_t lines, uint32_t hz) {
    if (width && (width > 3840 || !lines || lines > 8192 || !hz || hz > 240)) return false;
    return y700bw::submit([=](auto &s){ s.dp = y700bw::scanout(width,lines,hz); }, width != 0);
}
extern "C" void y700_bw_sleep(bool stopped) {
    y700bw::submit([=](auto &s){ s.sleeping = stopped; }, !stopped);
}
