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
    sm8750dp::PortState port{};
    sm8750dpbridge::DpBridge bridge;
    y700dp::Lease lease;
    bool ready = false, awake = false, pending = false, irq = false;
    bool online = false;
    bool disconnect = false, sleepAck = false, running = false;

    void signal() {
        pending = true;
        IOLockWakeup(lock, &pending, false);
    }
    static void event(void *ctx, const Sm8750PortEvent *raw) {
        if (!raw || raw->length != sm8750dp::kNotifyBytes) return;
        const auto e = sm8750dp::decodePortEvent(raw->data, raw->length);
        if (!e.valid || e.port != 0) return;
        auto *s = static_cast<Sm8750Dp *>(ctx);
        IOLockLock(s->lock);
        const auto step = sm8750dp::portStep(s->port, e);
        // Preserve an unplug even if the worker coalesces subsequent events.
        if (!y700dp::route(s->port) || (step.changes & (sm8750dp::kChOrientation |
            sm8750dp::kChPin | sm8750dp::kChMux))) {
            s->disconnect = true;
            s->irq = false;
        }
        s->irq |= e.dp && e.irq;
        s->signal();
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
    void process(const sm8750dp::PortState &p, bool enable, bool forceDrop, bool interrupt) {
        // Do not reacquire from a stale DSP notification after a UCSI
        // disconnect. A fresh DSP event can trigger a new acquisition.
        if (!forceDrop && lease.lanes && !lease.current(p)) { drop(); return; }
        if (forceDrop || !enable) drop();
        setProperty("AltMode", p.dp ? kOSBooleanTrue : kOSBooleanFalse);
        setProperty("Orientation", uint64_t(p.orientation), 32);
        setProperty("LaneCount", uint64_t(sm8750dp::plugPlan(p).lanes), 32);
        if (!enable || !y700dp::route(p)) return;
        if (!lease.lanes && !lease.acquire(p)) {
            setProperty("DPStatus", "route-unavailable");
            return;
        }
        if (!lease.current(p)) { drop(); return; }
        bridge.reconcile(p, true, interrupt);
        char status[192]{};
        bridge.formatStatus(status, sizeof status);
        setProperty("DPStatus", status);
        if (!bridge.linkUp() || bridge.activeMode() != 3 || !lease.current(p)) {
            drop();
            return;
        }
        setProperty("DPTimingModeId", uint64_t(bridge.timingId()), 32);
        setProperty("DPActiveMode", 3ULL, 32);
        setProperty("HPD", kOSBooleanTrue);
        __atomic_store_n(&online, true, __ATOMIC_RELEASE);
        setProperty("DPLink", kOSBooleanTrue);
    }
    static void worker(void *ctx, wait_result_t) {
        auto *s = static_cast<Sm8750Dp *>(ctx);
        for (;;) {
            IOLockLock(s->lock);
            while (!s->pending) IOLockSleep(s->lock, &s->pending, THREAD_UNINT);
            const auto p = s->port;
            const bool ack = s->sleepAck;
            const bool enable = s->ready && s->awake && !ack;
            const bool reset = s->disconnect, interrupt = s->irq;
            s->irq = s->pending = s->disconnect = s->sleepAck = false;
            IOLockUnlock(s->lock);
            s->process(p, enable, reset, interrupt);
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
            disconnect = true;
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
                if (!now) disconnect = true;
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
        if (provider->addPowerChild(this) != kIOReturnSuccess ||
            registerPowerDriver(this, sm8750power::powerStates(), sm8750power::kStateCount) != kIOReturnSuccess) {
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
        if (sm8750_port_events(&client, this) < 0) {
            PMstop();
            IOLockFree(lock);
            lock = nullptr;
            return false;
        }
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
