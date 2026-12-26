// SPDX-License-Identifier: BSD-2-Clause-Patent
// Included inside erhaipower. After successful channel registration the
// existing worker retains the service and its lock for the rest of the boot.
enum : unsigned { dockStarting, dockRunning, dockClosed };
static unsigned dockState;
static IOPMDriverAssertionID dockIdle;

static void dockKick() {
    // A DP publisher may hold the service lock. Never wait for power
    // there. Its normal worker pass samples the bits even on a missed kick.
    if (!IOLockTryLock(runtime.lock)) return;
    if (__atomic_load_n(&dockState,__ATOMIC_ACQUIRE)==dockRunning) signal();
    IOLockUnlock(runtime.lock);
}
static void dockRegister() {
    IOLockLock(runtime.lock);
    unsigned before=dockStarting;
    if (__atomic_compare_exchange_n(&dockState,&before,dockRunning,false,__ATOMIC_ACQ_REL,__ATOMIC_ACQUIRE)) {
        y700_dock_listen(dockKick);
        signal(); // also sample events that arrived before registration
    }
    IOLockUnlock(runtime.lock);
}
static void dockStop() {
    __atomic_store_n(&dockState,dockClosed,__ATOMIC_RELEASE);
    auto *lock = __atomic_load_n(&snapshotLock,__ATOMIC_ACQUIRE);
    if (!lock) return;
    IOLockLock(lock);
    y700_dock_listen(nullptr);
    signal();
    IOLockUnlock(lock);
}

static bool wantDockIdle() {
    if (__atomic_load_n(&dockState,__ATOMIC_ACQUIRE)!=dockRunning) return false;
    unsigned retired;
    if (y700_dock_users(&retired)) return true;
    // This worker is also the sole PAN publisher. A new cable may have
    // reached the snapshot while its callback waited for the DP lock.
    // Do not release against the previous cable's retirement in that gap.
    Sm8750PortEvent latest{};
    if (!dockIdle || y700_dp_snapshot(&latest)!=1 || latest.sequence==retired) return false;
    const auto event=sm8750dp::decodePortEvent(latest.data,latest.length);
    if (!event.valid || event.port || (event.svidPayload && event.svidPayload!=event.svid)) return false;
    sm8750dp::PortState port{};
    sm8750dp::portStep(port,event);
    return y700dp::mixed(port) || y700dp::route(port);
}

// Only the existing power worker touches the ID, outside all service locks.
// Root processes accepted requests asynchronously. Keep a refused release
// for the next normal pass, including after stop. Never veto demand sleep.
static void syncDockIdle() {
    if (bool(dockIdle) == wantDockIdle()) return;
    auto *root = IOService::getPMRootDomain();
    if (!root) return;
    if (!dockIdle && wantDockIdle())
        dockIdle = root->createPMAssertion(kIOPMDriverAssertionPreventSystemIdleSleepBit,
                                           kIOPMDriverAssertionLevelOn, runtime.service,
                                           "Y700 USB host or DisplayPort dock");
    if (dockIdle && !wantDockIdle() && root->releasePMAssertion(dockIdle) == kIOReturnSuccess)
        dockIdle = 0;
}
