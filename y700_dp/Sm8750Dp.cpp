// SPDX-License-Identifier: BSD-2-Clause-Patent
// TB322FC service using the link, AUX and DPU implementations from PR #533.
// One worker owns the shared route. The GLINK callback never performs I/O.
#include <IOKit/IOService.h>
#include <IOKit/IOLib.h>
#include <IOKit/IOLocks.h>
#include <kern/thread.h>
#include <Sm8750AdspContract.h>
#include <Sm8750PowerContract.h>
#include "Y700Dp.h"
#include "Sm8750DpBridge.h"
#include "Sm8750DpOut.h"

class Sm8750Dp : public IOService {
    OSDeclareDefaultStructors(Sm8750Dp)
    IOLock *lock = nullptr;
    y700dp::Reports reports;
    y700dp::Retry retry;
    uint32_t epoch = 0;
    sm8750dpbridge::DpBridge bridge;
    y700dp::Lease lease;
    bool ready = false, awake = false, pending = false;
    bool online = false;
    bool sleepAck = false, running = false;

    void signal() {
        pending = true;
        IOLockWakeup(lock, &pending, false);
    }
    void invalidate() {
        reports.reset = true;
        reports.irq = false;
        retry.clear();
        __atomic_add_fetch(&epoch, 1u, __ATOMIC_RELEASE);
    }
    static void event(void *ctx, const Sm8750PortEvent *raw) {
        auto *s = static_cast<Sm8750Dp *>(ctx);
        IOLockLock(s->lock);
        if (s->reports.accept(raw)) {
            if (s->reports.reset) __atomic_add_fetch(&s->epoch, 1u, __ATOMIC_RELEASE);
            s->retry.clear();
            s->signal();
        }
        IOLockUnlock(s->lock);
    }
    void drop() {
        __atomic_store_n(&online, false, __ATOMIC_RELEASE);
        if (lease.lanes) {
            bridge.reconcile({}, false, false);
            lease.release();
        }
        setProperty("DPLink", kOSBooleanFalse);
        setProperty("DPActiveMode", 0ULL, 32);
        setProperty("DPTimingModeId", 0ULL, 32);
        setProperty("HPD", kOSBooleanFalse);
    }
    // The worker alone touches the bridge. Return true only for a
    // potentially transient failure on a still-current connection.
    bool process(const sm8750dp::PortState &p, bool enable, bool reset, bool interrupt,
                 uint32_t generation, unsigned attempt) {
        setProperty("DPEventCount", uint64_t(p.events), 32);
        setProperty("DPHotplugHigh", p.hpd ? kOSBooleanTrue : kOSBooleanFalse);
        setProperty("AltMode", p.dp ? kOSBooleanTrue : kOSBooleanFalse);
        setProperty("Orientation", uint64_t(p.orientation), 32);
        setProperty("LaneCount", uint64_t(sm8750dp::plugPlan(p).lanes), 32);
        setProperty("DPPin", uint64_t(p.pin), 32);
        setProperty("DPMux", uint64_t(p.mux), 32);
        setProperty("DPRetry", uint64_t(attempt), 32);
        if (p.seen && !attempt)
            IOLog("Y700 DP: event=%u svid=%04x cc=%u mux=%u pin=%u hpd=%u enable=%u lanes=%u\n",
                  unsigned(p.events), unsigned(p.svid), unsigned(p.orientation), unsigned(p.mux),
                  unsigned(p.pin), unsigned(p.hpd), unsigned(enable), unsigned(sm8750dp::plugPlan(p).lanes));
        if (reset || !enable || !y700dp::route(p)) drop();
        if (!enable || !y700dp::route(p)) {
            setProperty("DPStatus", !enable ? "waiting-for-framebuffer-or-power" :
                        !p.seen ? "waiting-for-port0" : !p.dp ? "not-dp" :
                        !p.hpd ? "hpd-low" : "invalid-pin-or-orientation");
            return false;
        }
        bridge.bindEpoch(&epoch, generation);
        if (!bridge.sameConnection()) return false;
        if (!lease.lanes && !lease.acquire(p)) {
            setProperty("DPStatus", "route-unavailable");
            IOLog("Y700 DP: AUX switch unavailable (try %u)\n", attempt);
            return true;
        }
        if (!lease.current(p) || !bridge.sameConnection()) {
            drop();
            setProperty("DPStatus", "route-revoked");
            return false;
        }
        bridge.reconcile(p, true, interrupt);
        char status[256]{};
        bridge.formatStatus(status, sizeof status);
        setProperty("DPStatus", status);
        IOLog("Y700 DP: port0 cc=%u mux=%u pin=%u irq=%u try=%u %s\n",
              p.orientation, p.mux, p.pin, interrupt, attempt, status);
        const bool valid = lease.current(p) && bridge.sameConnection();
        if (!valid || !bridge.linkUp() || bridge.activeMode() != 3) {
            const bool again = valid && bridge.retryable();
            drop();
            return again;
        }
        setProperty("DPTimingModeId", uint64_t(bridge.timingId()), 32);
        setProperty("DPActiveMode", 3ULL, 32);
        setProperty("HPD", kOSBooleanTrue);
        __atomic_store_n(&online, true, __ATOMIC_RELEASE);
        setProperty("DPLink", kOSBooleanTrue);
        return false;
    }
    static void worker(void *ctx, wait_result_t) {
        auto *s = static_cast<Sm8750Dp *>(ctx);
        for (;;) {
            IOLockLock(s->lock);
            while (!s->pending) IOLockSleep(s->lock, &s->pending, THREAD_UNINT);
            const auto state = s->reports;
            const bool ack = s->sleepAck;
            const bool awake = s->awake && !ack, ready = s->ready;
            const uint32_t generation = __atomic_load_n(&s->epoch, __ATOMIC_ACQUIRE);
            const unsigned attempt = s->retry.attempts;
            s->reports.irq = s->reports.reset = s->pending = s->sleepAck = false;
            IOLockUnlock(s->lock);
            s->setProperty("DPSequence", uint64_t(state.sequence), 32);
            s->setProperty("DPAwake", awake ? kOSBooleanTrue : kOSBooleanFalse);
            s->setProperty("DPFramebufferReady", ready ? kOSBooleanTrue : kOSBooleanFalse);
            const bool again = s->process(state.port, ready && awake, state.reset,
                                          state.irq, generation, attempt);
            IOLockLock(s->lock);
            if (!s->pending) {
                if (again) s->retry.arm();
                else s->retry.clear();
            }
            IOLockUnlock(s->lock);
            if (ack) s->acknowledgeSetPowerState();
        }
    }
public:
    IOReturn setPowerState(unsigned long state, IOService *) override {
        IOLockLock(lock);
        bool ack = false;
        if (state == sm8750power::kOff) {
            ack = running && awake;
            awake = false;
            invalidate();
            sleepAck |= ack;
        } else {
            awake = true;
        }
        signal();
        IOLockUnlock(lock);
        // Same asynchronous acknowledgement budget as ErhaiPump.cpp:60.
        return ack ? 5000000 : sm8750power::kAckNow;
    }
    using IOService::callPlatformFunction;
    IOReturn callPlatformFunction(const OSSymbol *name, bool wait, void *a, void *b, void *c, void *d) override {
        if (name && name->isEqualTo("Y700DpFramebuffer")) {
            // The external IOMFB sends this after both safe buffers were mapped.
            const bool revoked = __atomic_load_n(&online, __ATOMIC_ACQUIRE) && !y700_dp_current();
            IOLockLock(lock);
            const bool now = a != nullptr;
            if (ready != now || revoked) {
                ready = now;
                if (!now) invalidate();
                signal();
            } else if (ready && awake && retry.tick()) {
                signal();
            }
            IOLockUnlock(lock);
            return kIOReturnSuccess;
        }
        if (name && name->isEqualTo("Sm8750DpTiming"))
            return reinterpret_cast<uintptr_t>(a) == erhaidpext::kDefaultTimingId ?
                   kIOReturnSuccess : kIOReturnBadArgument;
        if (name && name->isEqualTo("Sm8750DpExtFlip")) {
            const auto address = reinterpret_cast<uintptr_t>(a);
            if (!erhaidpext::frame(address)) return kIOReturnBadArgument;
            if (!__atomic_load_n(&online, __ATOMIC_ACQUIRE) || !y700_dp_current()) return kIOReturnNotReady;
            return sm8750dpout::flipTo(uint32_t(address), static_cast<uint32_t *>(b)) ?
                   kIOReturnSuccess : kIOReturnTimeout;
        }
        return IOService::callPlatformFunction(name, wait, a, b, c, d);
    }
    bool start(IOService *provider) override {
        if (!IOService::start(provider)) return false;
        lock = IOLockAlloc();
        if (!lock) return false;
        // DWC3 gates shared USB3 clocks in sleepPowerDown. The PM child
        // must drain the link and acknowledge before the parent can do so.
        PMinit();
        const bool joined = y700dp::joinParent(
            [this, provider] { return provider->addPowerChild(this) == kIOReturnSuccess; },
            [](unsigned ms) { IOSleep(ms); });
        if (!joined ||
            registerPowerDriver(this, sm8750power::powerStates(), sm8750power::kStateCount) != kIOReturnSuccess) {
            IOLog("Y700 DP: PM registration failed (DWC3 child=%u)\n", joined);
            PMstop();
            IOLockFree(lock);
            lock = nullptr;
            return false;
        }
        changePowerStateTo(sm8750power::kOn);
        bridge.setOwner(this);
        bridge.setEnableMode(3);
        setProperty("DPEnableMode", 3ULL, 32);
        static const Sm8750PortClient client = {event};
        const int slot = sm8750_port_events(&client, this);
        if (slot < 0) {
            IOLog("Y700 DP: GLINK registration failed (%d)\n", slot);
            PMstop();
            IOLockFree(lock);
            lock = nullptr;
            return false;
        }
        Sm8750PortEvent saved{};
        const int replay = y700_dp_snapshot(&saved);
        if (replay == 1) event(this, &saved);
        IOLog("Y700 DP: registered slot=%d snapshot=%d seq=%u\n", slot, replay, saved.sequence);
        // No unregister exists. Keep the callback target resident even if the
        // kernel cannot start its thread. No route was acquired in that case.
        retain();
        thread_t thread = nullptr;
        if (kernel_thread_start(worker, this, &thread) != KERN_SUCCESS) {
            PMstop();
            IOLog("Sm8750Dp: worker unavailable, external output disabled\n");
            return false;
        }
        thread_deallocate(thread);
        IOLockLock(lock);
        running = true;
        IOLockUnlock(lock);
        registerService();
        return true;
    }
};
OSDefineMetaClassAndStructors(Sm8750Dp, IOService)
