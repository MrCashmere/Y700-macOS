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
#include "LiveDock.h"

class Sm8750Dp : public IOService {
    OSDeclareDefaultStructors(Sm8750Dp)
    IOLock *lock = nullptr;
    IOLock *scanLock = nullptr;
    y700dp::Menu menu;
    erhaidpext::Catalog next;
    y700dp::Reports reports;
    y700dp::Retry retry;
    uint32_t epoch = 0, servedCable=0;
    sm8750dpbridge::DpBridge bridge;
    y700dp::Lease lease;
    y700dock::LiveDock dock{bridge};
    bool draining=false;
    bool ready = false, awake = false, pending = false;
    bool online = false;
    bool sleepAck = false, running = false;

    void signal() {
        pending = true;
        IOLockWakeup(lock, &pending, false);
    }
    void invalidate() {
        y700dock::loans.revoke();
        reports.reset = true;
        reports.irq = false;
        retry.clear();
        __atomic_add_fetch(&epoch, 1u, __ATOMIC_RELEASE);
    }
    static void event(void *ctx, const Sm8750PortEvent *raw) {
        auto *s = static_cast<Sm8750Dp *>(ctx);
        IOLockLock(s->lock);
        const auto cable=s->reports.cable;
        if (s->reports.accept(raw)) {
            if (s->reports.cable!=cable) y700dock::loans.revoke();
            if (s->reports.reset) __atomic_add_fetch(&s->epoch, 1u, __ATOMIC_RELEASE);
            s->retry.clear();
            s->signal();
        }
        IOLockUnlock(s->lock);
    }
    bool stopVideo(bool retime=false) {
        __atomic_store_n(&online, false, __ATOMIC_RELEASE);
        // A routine retime must retain the queued raster and USB loan
        // while the DSP drains its four outstanding periods.
        for (unsigned i=0; !dock.stopSound(retime); ++i) {
            if (i==100) return false;
            IOSleep(5);
        }
        if (lease.lanes) {
            // Never rebind to a replacement cable for a sink undo.
            if (!bridge.sameConnection() || !y700_dp_current())
                bridge.releaseSink(false,&epoch,0);
            bridge.reconcile({},false,false);
            if (bridge.linkUp() || bridge.stopPending() || sm8750dpout::active()) return false;
        }
        return true;
    }
    bool drop() {
        draining=true;
        offline();
        if (!stopVideo() || !dock.close()) return false;
        draining=false;
        lease.release();
        return true;
    }
    void offline() {
        setProperty("Y700DPAudio", kOSBooleanFalse);
        setProperty("DPLink", kOSBooleanFalse);
        removeProperty("Y700DPOutput");
        setProperty("DPActiveMode", 0ULL, 32);
        setProperty("DPTimingModeId", 0ULL, 32);
        setProperty("HPD", kOSBooleanFalse);
    }
    // The worker alone touches the bridge. Return true only for a
    // potentially transient failure on a still-current connection.
    bool process(const sm8750dp::PortState &p, bool enable, bool reset, bool interrupt, uint32_t cable,
                 uint32_t generation, unsigned attempt, erhaidpext::Timing choice) {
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
        const bool mixed=enable && y700dp::mixed(p);
        const bool retain=mixed && servedCable==cable && dock.shared && y700_dp_current();
        if (draining || !enable || servedCable!=cable || ((reset || !y700dp::route(p)) && !retain)) {
            if (!drop()) return true;
        } else if (reset && retain) {
            if (!stopVideo()) {draining=true; return true;}
            offline();
        }
        servedCable=cable;
        if (mixed && !p.hpd) {
            bridge.bindEpoch(&epoch,generation);
            if (!bridge.sameConnection()) return false;
            if (!lease.lanes && !lease.acquire(p,true)) return true;
            if (!dock.open(p) || !dock.shared) {drop(); return true;}
            setProperty("DPStatus","hpd-low-usb-ready");
            return false;
        }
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
        const bool retrain=choice.id || (interrupt && bridge.linkUp() && !bridge.healthyIrq());
        if (retrain && !stopVideo(true)) {
            draining=true;
            return true;
        }
        if (!bridge.linkUp()) {
            if (!dock.prepare(p)) {
                drop();
                return true;
            }
            bridge.choose(choice,false);
            bridge.reconcile(p,true,false);
        }
        char status[256]{};
        bridge.formatStatus(status, sizeof status);
        setProperty("DPStatus", status);
        IOLog("Y700 DP: port0 cc=%u mux=%u pin=%u irq=%u try=%u %s\n",
              p.orientation, p.mux, p.pin, interrupt, attempt, status);
        const bool valid = lease.current(p) && bridge.sameConnection();
        if (!valid || !bridge.linkUp() || bridge.activeMode() != 3 || !bridge.catalog(next)) {
            const bool again = valid && bridge.retryable();
            next.count=next.activeId=0;
            // Keep a live USB loan across a failed modeset and RGB fallback.
            if ((choice.id || dock.shared) && valid) {
                offline();
                if (!stopVideo(choice.id!=0)) draining=true;
            } else drop();
            return again;
        }
        setProperty("Y700DPAudio",dock.startSound()?kOSBooleanTrue:kOSBooleanFalse);
        setProperty("DPTimingModeId", uint64_t(bridge.timingId()), 32);
        // Expose the accepted raster and negotiated rate together. The
        // pin assignment's maximum lane count can differ from the link.
        if (const auto *mode=next.find(bridge.timingId())) {
            const auto link=bridge.trainedLink();
            char output[96];
            snprintf(output,sizeof output,"%ux%u @ %u Hz   %s x%u   %s%s",
                     mode->width,mode->height,mode->refreshHz,
                     link.rateKhz==sm8750dp::kDpHbr3Khz?"HBR3":
                     link.rateKhz==sm8750dp::kDpHbr2Khz?"HBR2":
                     link.rateKhz==sm8750dp::kDpHbrKhz?"HBR":"RBR",link.lanes,
                     erhaidpext::rgb565(mode->width,mode->height)?"FB 565":"FB 8888",
                     bridge.compressed()?" DSC 8 bpp":"");
            setProperty("Y700DPOutput",output);
        }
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
            const auto *prior=s->menu.live.find(s->menu.live.activeId);
            const auto previous=prior?*prior:erhaidpext::Timing{};
            const auto choice=s->menu.begin(state.reset || !ready || !awake);
            s->reports.irq = s->reports.reset = s->pending = s->sleepAck = false;
            IOLockUnlock(s->lock);
            // Let an old flip finish before touching link clocks. Never
            // hold the GLINK/service lock across MMIO or link training.
            IOLockLock(s->scanLock);
            const auto before=s->bridge.activations();
            s->next={};
            s->setProperty("DPSequence", uint64_t(state.sequence), 32);
            s->setProperty("DPAwake", awake ? kOSBooleanTrue : kOSBooleanFalse);
            s->setProperty("DPFramebufferReady", ready ? kOSBooleanTrue : kOSBooleanFalse);
            bool again = s->process(state.port, ready && awake, state.reset,
                                    state.irq, state.cable, generation, attempt, choice);
            const bool fallback = choice.id && !s->next.count &&
                generation==__atomic_load_n(&s->epoch,__ATOMIC_ACQUIRE);
            if (fallback && !s->draining) {
                if (previous.id && s->dock.shared && choice==y700dp::entry(qhd8::target,choice.id))
                    again=s->process(state.port,ready && awake,false,false,state.cable,generation,attempt,previous);
                if (!s->next.count && !s->draining)
                    again=s->process(state.port,ready && awake,false,false,state.cable,generation,attempt,{});
            }
            if (s->dock.paused && !s->draining && !s->next.count && !s->dock.stopSound())
                s->draining=true;
            IOLockLock(s->lock);
            if (generation!=__atomic_load_n(&s->epoch,__ATOMIC_ACQUIRE)) s->next={};
            const auto old=s->menu.live.activeId;
            // A link-status IRQ may have rebuilt the very same mode on
            // front A while IOMFB still considers B the current front.
            const bool replug=!choice.id && s->bridge.activations()!=before;
            s->menu.finish(s->next,state.reset || replug, fallback ? choice : erhaidpext::Timing{});
            const auto serial=s->menu.live.generation;
            const bool changed=old!=s->next.activeId || state.reset || fallback || replug;
            if (!s->pending) {
                if (again) s->retry.arm();
                else s->retry.clear();
            }
            IOLockUnlock(s->lock);
            IOLockUnlock(s->scanLock);
            if (changed && s->next.count) {
                IOLog("Y700 DP: menu=%u modes=%u active=%u fallback=%u\n",
                      serial,s->next.count,s->next.activeId,unsigned(fallback));
                for (uint32_t i=0;i<s->next.count;i++) {
                    const auto &t=s->next.items[i];
                    IOLog("Y700 DP: timing=%u %ux%u@%u pixel=%u buffers=%u ppc=%u bus=%u\n",
                          t.id,t.width,t.height,t.refreshHz,t.pixelHz,
                          erhaidpext::doubleBuffered(t.width,t.height)?2u:1u,
                          erhaidpext::wideBus(t)?2u:1u,erhaidpext::busTiming(t).pixelHz);
                }
            }
            if (s->draining) {
                // The USB and DSP workers need to finish without scanLock.
                // Retain the PM acknowledgement and retry the same cleanup.
                IOSleep(25);
                IOLockLock(s->lock);
                s->sleepAck|=ack;
                s->signal();
                IOLockUnlock(s->lock);
            } else if (ack) s->acknowledgeSetPowerState();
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
            // Poll and copy a coherent table after mapping the shared span.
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
            const bool updating=menu.changing();
            if (b && !updating) {
                auto *result=static_cast<erhaidpext::Catalog *>(b);
                if (ready && awake && !revoked && !reports.reset && __atomic_load_n(&online,__ATOMIC_ACQUIRE))
                    *result=menu.live;
                else *result={};
            }
            IOLockUnlock(lock);
            return updating?kIOReturnBusy:kIOReturnSuccess;
        }
        if (name && name->isEqualTo("Sm8750DpTiming")) {
            const auto id=reinterpret_cast<uintptr_t>(a), serial=reinterpret_cast<uintptr_t>(b);
            if (id>UINT32_MAX || serial>UINT32_MAX) return kIOReturnBadArgument;
            IOLockLock(lock);
            const bool accepted=ready && awake && !reports.reset && __atomic_load_n(&online,__ATOMIC_ACQUIRE) &&
                                menu.queue(uint32_t(serial),uint32_t(id));
            if (accepted && menu.requested.id) signal();
            IOLockUnlock(lock);
            return accepted?kIOReturnSuccess:kIOReturnNotReady;
        }
        const bool flip=name && name->isEqualTo("Sm8750DpExtFlip");
        if (flip || (name && name->isEqualTo("Sm8750DpExtVblank"))) {
            const auto address = reinterpret_cast<uintptr_t>(a);
            const auto serial=reinterpret_cast<uintptr_t>(c), id=reinterpret_cast<uintptr_t>(d);
            if ((flip ? !erhaidpext::frame(address) : !address || address>2000) ||
                serial>UINT32_MAX || id>UINT32_MAX) return kIOReturnBadArgument;
            if (!IOLockTryLock(scanLock)) return kIOReturnNotReady;
            IOLockLock(lock);
            const bool ok=ready && awake && !reports.reset && __atomic_load_n(&online,__ATOMIC_ACQUIRE) &&
                          menu.permit(uint32_t(serial),uint32_t(id),flip);
            IOLockUnlock(lock);
            IOReturn result=kIOReturnNotReady;
            if (ok && y700_dp_current()) {
                auto *us=static_cast<uint32_t *>(b);
                const bool done=flip ? sm8750dpout::flipTo(uint32_t(address),us)
                                     : sm8750dpout::waitFrameLead(uint32_t(address),us);
                result=done?kIOReturnSuccess:kIOReturnTimeout;
            }
            IOLockUnlock(scanLock);
            return result;
        }
        return IOService::callPlatformFunction(name, wait, a, b, c, d);
    }
    bool start(IOService *provider) override {
        if (!IOService::start(provider)) return false;
        lock = IOLockAlloc();
        if (!lock) return false;
        scanLock=IOLockAlloc();
        if (!scanLock) { IOLockFree(lock); lock=nullptr; return false; }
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
            IOLockFree(scanLock);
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
            IOLockFree(scanLock);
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
