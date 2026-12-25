// SPDX-License-Identifier: LicenseRef-MITNC-1.0
// Real service callbacks, one worker iteration and the real USB/FSA owners.
// Model only IOKit scheduling, link training and hardware effects.
#include "PanelSleep.h"
#include "PortEvents.h"
#include "Cable.h"
#include <cassert>
#include <cstdio>
#include <cstring>
#include <initializer_list>
extern "C" void y700_pan_reset();
extern "C" int y700_dp_attached();
extern "C" void y700_port_status(unsigned,unsigned);
static unsigned switches;
static bool detachOnRelease, failRestore;
static const uint8_t *duringTrain;
extern "C" int y700_accessory_switch(unsigned port,unsigned mode) {
    if (port==1 && mode>=2) ++switches;
    if (port==1 && !mode && failRestore) return 0;
    if (port==1 && !mode && detachOnRelease) {
        detachOnRelease=false;
        y700_port_status(1,0);
        y700_port_status(1,1u<<19);
    }
    return 1;
}
extern "C" int y700_accessory_poll(unsigned,unsigned) {return 1;}
extern "C" void *IOLockAlloc() {static int token; return &token;}
extern "C" void IOLockFree(void *) {}
extern "C" void IOLockLock(void *) {}
extern "C" void IOLockUnlock(void *) {}
using IOLock=void;
using wait_result_t=int;
void IOLockWakeup(void *,void *,bool) {}
void IOLockSleep(void *,void *,int) {assert(false);}
void IOSleep(unsigned) {}
void IOLog(const char *,...) {}
enum {THREAD_UNINT};
constexpr bool kOSBooleanTrue=true, kOSBooleanFalse=false;
namespace sm8750display {
enum {kUnknown=-1,kOff,kOn};
struct Follow {int value=kOn; int state() {return value;}};
}
namespace sm8750power {enum {kOff,kOn,kAckNow=0};}
using IOService=void;
using IOReturn=int;
namespace qhd8 {static constexpr sm8750dp::DpExternalTiming target{};}
namespace sm8750dpout {
bool stuck=false;
bool active() {return stuck;}
}
namespace sm8750dpbridge {
struct DpBridge {
    const uint32_t *epoch=nullptr;
    uint32_t ticket=0;
    unsigned starts=0, checks=0;
    bool running=false, healthy=true, fail=false;
    void bindEpoch(const uint32_t *p,uint32_t value) {epoch=p; ticket=value;}
    bool sameConnection() {return epoch && *epoch==ticket;}
    void releaseSink(bool,const uint32_t *,unsigned) {}
    void reconcile(sm8750dp::PortState,bool start,bool) {
        if(start) {assert(sameConnection() && y700_dp_current()); ++starts;}
        if (start && duringTrain) {
            assert(sm8750_port_publish(duringTrain,32)==2);
            duringTrain=nullptr;
        }
        running=start && !fail;
    }
    bool linkUp() {return running;}
    bool stopPending() {return false;}
    bool healthyIrq() {++checks; return healthy;}
    bool retryable() {return true;}
    void choose(erhaidpext::Timing,bool) {}
    void formatStatus(char *,size_t) {}
    unsigned activeMode() {return running?3:0;}
    unsigned timingId() {return erhaidpext::kDefaultTimingId;}
    sm8750dp::DpLink trainedLink() {return {sm8750dp::kDpHbr3Khz,2};}
    bool compressed() {return false;}
    unsigned activations() {return starts;}
    bool catalog(erhaidpext::Catalog &out) {
        out.count=1; out.activeId=timingId(); out.items[0]=erhaidpext::kTimings[0];
        return running;
    }
};
}
namespace y700dock {
static Cable loans;
struct LiveDock {
    sm8750dpbridge::DpBridge &bridge;
    bool shared=false, paused=false;
    bool open(const sm8750dp::PortState &p) {
        if(!shared && y700dp::mixed(p)) {
            if(!loans.offer(p.pin,p.orientation+1)) return false;
            shared=true;
        }
        return true;
    }
    bool prepare(const sm8750dp::PortState &p) {return open(p);}
    bool close() {
        assert(!bridge.linkUp() && !sm8750dpout::active());
        if (!loans.retire()) return false;
        shared=false;
        return true;
    }
    bool startSound() {return false;}
    bool stopSound(bool=false) {return true;}
};
}
struct Sm8750Dp {
    bool guard=false;
    unsigned acks=0;
    erhaidpext::Catalog snapshot{};
    void setProperty(const char *key,bool value) {
        if (!strcmp(key,"Y700DPSleepGuard")) guard=value;
    }
    void setProperty(const char *,const char *) {}
    void setProperty(const char *,uint64_t,int) {}
    void removeProperty(const char *) {}
    void acknowledgeSetPowerState() {++acks;}
#include "service.inc"
#include "power.inc"
    enum {kIOReturnBusy,kIOReturnSuccess};
    int poll(bool present=true) {
        void *a=present?this:nullptr;
        void *b=&snapshot;
#include "framebuffer.inc"
    }
    void run() {assert(pending); worker(this,0);}
    void power(bool dark) {
        display.value=dark?sm8750display::kOff:sm8750display::kOn;
        displayChanged(this,display.value); run();
    }
};
static bool wakeBeforeCallback;
static bool omitCallback;
static void deliver(void *ctx, const Sm8750PortEvent *msg) {
    if (!omitCallback) Sm8750Dp::event(ctx,msg);
}
static void first(void *ctx, const Sm8750PortEvent *msg) {
    if (!wakeBeforeCallback) return;
    wakeBeforeCallback=false;
    auto &dp=*static_cast<Sm8750Dp *>(ctx);
    const unsigned before=switches;
    dp.power(false);
    assert(switches==before || (dp.online && dp.lease.orientation==msg->data[13]));
}
int main() {
    using namespace y700dock;
    Sm8750Dp dp;
    dp.awake=true;
    dp.running=true;
    const Sm8750PortClient earlier{first};
    assert(sm8750_port_events(&earlier,&dp)>=0);
    const Sm8750PortClient client{deliver};
    assert(sm8750_port_events(&client,&dp)>=0);
    uint8_t pan[32]{12,128,0,0,2,0,0,0,0x16,0,1,0xff,0,1,3,0,0,0,1,0xff,0x44};
    auto publish=[&](unsigned bytes=32){assert(sm8750_port_publish(pan,bytes)==2);};
    y700_port_status(1,1u<<19);
    publish(); dp.poll(); dp.run();
    const auto old=loans.available();
    assert(old && loans.pin(old) && dp.guard && dp.online);
    pan[20]|=0x80;
    publish(); dp.run();
    assert(dp.bridge.starts==1);
    dp.bridge.healthy=false; dp.bridge.fail=true;
    publish(); dp.run();
    assert(!dp.online && dp.retry.ticks && loans.available()==old);
    dp.bridge.fail=false;
    dp.poll(); dp.run();
    assert(dp.online && dp.bridge.starts==3 && loans.available()==old);
    dp.power(true);
    publish(); dp.run();
    assert(!dp.online && dp.guard && loans.available()==old);
    // A power session reset clears the snapshot without a PAN callback.
    y700_pan_reset(); y700_port_status(1,0);
    dp.poll();
    assert(dp.pending);
    dp.run();
    assert(dp.draining && dp.guard && !loans.available());
    assert(loans.unpin(old)); dp.run();
    assert(!dp.draining && !dp.guard && !dp.lease.lanes);
    y700_port_status(1,1u<<19);
    dp.power(false);
    assert(!dp.online && !loans.available() && dp.bridge.starts==3);
    pan[13]=0; publish(); dp.run();
    assert(dp.online && loans.available() && loans.available()!=old && !dp.lease.orientation);
    // A truncated notification also invalidates the published snapshot.
    sm8750dpout::stuck=true;
    publish(16); dp.poll(); dp.run();
    assert(dp.draining && dp.guard && dp.lease.lanes);
    sm8750dpout::stuck=false; dp.run();
    assert(!dp.guard && !dp.lease.lanes && !dp.online);
    publish(); dp.run();
    assert(dp.online && dp.guard);
    // A UCSI detach can precede a new PAN. Reattachment on its own
    // must not reuse the old orientation or offer another USB ticket.
    dp.power(true);
    y700_port_status(1,0);
    dp.poll(); dp.run();
    assert(!dp.lease.lanes && !loans.available());
    y700_port_status(1,1u<<19);
    dp.power(false);
    assert(!dp.online && !loans.available());
    pan[13]=1; publish(); dp.run();
    assert(dp.online && dp.lease.orientation==1);
    // Both UCSI reports arrive within a single framebuffer poll interval.
    // Cover two-lane hubs and the four-lane path which drops its lease
    // altogether in display sleep. Only a new PAN can confirm orientation.
    for (unsigned pin : {4u,6u,3u,5u}) {
        pan[14]=pin%2 ? 2 : 3;
        pan[20]=0x40|pin;
        publish(); dp.run();
        assert(dp.online);
        dp.power(true);
        const auto starts=dp.bridge.starts;
        y700_port_status(2,0);
        Sm8750PortEvent live{};
        assert(y700_dp_snapshot(&live));
        y700_port_status(1,0);
        y700_port_status(1,1u<<19);
        dp.power(false);
        assert(!dp.online && !dp.guard && !loans.available() && dp.bridge.starts==starts);
        pan[13]^=1;
        publish(); dp.run();
        assert(dp.online && dp.lease.orientation==pan[13] && dp.bridge.starts==starts+1);
    }
    puts("PASS sub-poll replug and reversed orientation on pins C/D/E/F");
    // No HPD-low or PAN detach. UCSI confirmed the old lease ended
    // before the new (same pin and orientation) PAN arrived.
    for (unsigned pin : {5u,4u,6u,3u}) {
        pan[14]=pin%2 ? 2 : 3;
        pan[20]=0x40|pin;
        publish(); dp.run();
        assert(dp.online);
        const auto starts=dp.bridge.starts, serial=dp.menu.live.generation;
        const auto ticket=loans.available();
        y700_port_status(1,0); y700_port_status(1,1u<<19);
        publish(); dp.poll(); dp.run();
        assert(dp.online || dp.pending || dp.retry.ticks);
        if (dp.retry.ticks) dp.poll();
        if (dp.pending) dp.run();
        assert(dp.online && dp.bridge.starts==starts+1 && dp.menu.live.generation!=serial);
        if (ticket) assert(loans.available() && loans.available()!=ticket);
    }
    // The producer publishes before delivering the callbacks. Wake the
    // worker from the first callback, ahead of the DP callback.
    dp.power(true);
    y700_port_status(1,0); y700_port_status(1,1u<<19);
    pan[13]^=1; wakeBeforeCallback=true; publish();
    if (dp.pending) dp.run();
    assert(dp.online && dp.lease.orientation==pan[13]);
    // Power-up can be posted while the worker is still draining for PM.
    sm8750dpout::stuck=true;
    assert(dp.setPowerState(sm8750power::kOff,nullptr)==5000000);
    dp.run();
    assert(dp.draining && dp.sleepAck && dp.acks==0);
    sm8750dpout::stuck=false;
    dp.setPowerState(sm8750power::kOn,nullptr);
    dp.run();
    assert(!dp.draining && dp.acks==1 && dp.pending);
    dp.run();
    assert(dp.online && !dp.sleepAck && !dp.pending && dp.acks==1);
    // The single valid PAN arrives before the UCSI grant. No additional
    // PAN is required when admission finally occurs after 20 seconds.
    for (unsigned pin : {3u,4u}) {
        y700_port_status(1,0);
        pan[14]=pin%2 ? 2 : 3;
        pan[20]=0x40|pin;
        pan[13]^=1;
        publish(); dp.run();
        const auto before=switches;
        for (unsigned poll=0;poll<40;++poll) {
            dp.poll();
            if (dp.pending) dp.run();
        }
        assert(!dp.online && !dp.retry.attempts && switches==before);
        y700_port_status(1,1u<<19);
        dp.poll(); dp.run();
        assert(dp.online && dp.lease.orientation==pan[13] && switches==before+1);
    }
    // A second detach during the old route's FSA restore invalidates the
    // PAN selected at the beginning of this worker iteration.
    const auto before=switches;
    pan[13]^=1;
    detachOnRelease=true;
    publish(); dp.run();
    assert(!detachOnRelease && switches==before && !dp.online && !loans.available());
    dp.poll(); dp.run();
    assert(!dp.guard && !dp.lease.lanes && !dp.retry.ticks);
    pan[13]^=1;
    publish(); dp.run();
    assert(dp.online && dp.lease.orientation==pan[13]);
    // A stale ticket may be held by the USB worker during a same-pin
    // replug. Retrain only once it is released, then exercise AUX retry.
    const auto held=loans.available();
    assert(held && loans.pin(held));
    y700_port_status(1,0); y700_port_status(1,1u<<19);
    publish(); dp.run();
    assert(dp.draining && !dp.online && !loans.available());
    for (unsigned i=0;i<8;++i) {
        dp.run();
        assert(dp.draining && !dp.retry.attempts && !dp.retry.ticks);
    }
    assert(loans.unpin(held));
    dp.bridge.fail=true;
    dp.run();
    assert(!dp.draining && !dp.online && dp.retry.ticks==1);
    dp.bridge.fail=false;
    dp.poll(); dp.run();
    assert(dp.online && loans.available() && loans.available()!=held);
    // A failed restore leaves the FSA dirty. A later retry must restore
    // the old route before selecting the new orientation.
    const auto priorSwitches=switches;
    failRestore=true;
    pan[13]^=1;
    publish(); dp.run();
    assert(!dp.online && !dp.lease.lanes && switches==priorSwitches && dp.retry.ticks==1);
    failRestore=false;
    dp.poll(); dp.run();
    assert(dp.online && dp.lease.orientation==pan[13] && switches==priorSwitches+1);
    puts("PASS same-pin UCSI replug, callback race, PM wake, delayed admission, late detach and retry");
    // Exercise every old/new pin pair without recreating the worker. Vary
    // cable direction, panel power, PAN ordering and the poll between plugs.
    auto selectPin=[&](unsigned pin) {
        pan[14]=pin%2 ? 2 : 3;
        pan[20]=0x40|pin;
    };
    for (unsigned from=3;from<=6;++from) for (unsigned to=3;to<=6;++to) {
        for (unsigned scenario=0;scenario<16;++scenario) {
            selectPin(from);
            publish(); dp.run();
            assert(dp.online && y700_dp_current());
            const auto ticket=loans.available();
            const bool asleep=scenario&2, panFirst=scenario&4;
            if (asleep) dp.power(true);
            y700_port_status(1,0);
            if (scenario&8) {
                dp.poll();
                if (dp.pending) dp.run();
                assert(!dp.online && !loans.available());
            }
            const auto before=dp.bridge.starts;
            if (!panFirst) y700_port_status(1,1u<<19);
            selectPin(to);
            pan[13]^=scenario&1;
            publish(); dp.run();
            if (panFirst) {
                assert(!dp.online && dp.bridge.starts==before && !dp.retry.attempts);
                y700_port_status(1,1u<<19);
                dp.poll();
                if (dp.pending) dp.run();
            }
            if (asleep) {
                assert(!dp.online && dp.bridge.starts==before);
                dp.power(false);
            }
            assert(dp.online && dp.guard && y700_dp_current() && dp.bridge.starts==before+1);
            assert(dp.lease.orientation==pan[13] && dp.lease.lanes==(to%2 ? 4u : 2u));
            assert(bool(loans.available())==(to%2==0));
            if (ticket) assert(loans.available()!=ticket);
        }
    }
    puts("PASS 256 DP replug cases with one worker, all C/D/E/F transitions and both notification orders");
    // The PMIC producer still commits each event. Suppress only the DP
    // callback so a framebuffer poll sees the most recent snapshot.
    for (unsigned pin : {4u,6u,3u,5u}) {
        selectPin(pin);
        dp.bridge.healthy=true;
        publish(); dp.run();
        assert(dp.online && dp.lease.orientation==pan[13]);
        const auto ticket=loans.available();
        const auto starts=dp.bridge.starts, menu=dp.menu.live.generation;
        // A monitor behind a dock can go away and come back without
        // changing the upstream UCSI attachment, orientation or pin.
        omitCallback=true;
        pan[20]=pin; publish();
        pan[20]|=0x40; publish();
        assert(!dp.pending);
        dp.bridge.healthy=false;
        dp.poll(); dp.run();
        assert(dp.online && dp.bridge.starts==starts+1 && dp.menu.live.generation!=menu);
        assert(loans.available()==ticket);
        // A repeated HPD-high report with a healthy sink must not cycle
        // the shared PHY, and an unchanged snapshot needs no further AUX.
        dp.bridge.healthy=true;
        publish(); dp.poll(); dp.run();
        const auto checks=dp.bridge.checks;
        for (unsigned i=0;i<40;++i) dp.poll();
        assert(dp.online && !dp.pending && dp.bridge.starts==starts+1);
        assert(dp.bridge.checks==checks && loans.available()==ticket);
        // A missing low callback alone must take the old catalog offline
        // immediately. A single high publication can subsequently recover.
        pan[20]=pin; publish(); dp.poll();
        assert(!dp.snapshot.count);
        dp.run();
        assert(!dp.online && loans.available()==ticket);
        pan[20]|=0x40; publish(); dp.poll(); dp.run();
        assert(dp.online && dp.bridge.starts==starts+2);
        // The low callback is delayed until after the new high. Only the
        // sequence gap witnesses the omitted notification.
        pan[20]=pin; publish();
        Sm8750PortEvent delayed{};
        assert(y700_dp_snapshot(&delayed));
        omitCallback=false;
        dp.bridge.healthy=false;
        pan[20]|=0x40; publish(); dp.run();
        assert(dp.bridge.starts==starts+3 && dp.online && loans.available()==ticket);
        Sm8750Dp::event(&dp,&delayed);
        assert(!dp.pending && dp.online);
        dp.bridge.healthy=true;
        pan[12]=1; publish();
        assert(!dp.pending);
        pan[12]=0; publish(); dp.run();
        assert(dp.bridge.starts==starts+3 && loans.available()==ticket);
        // Invalidate the previous orientation, take the framebuffer down,
        // then grant UCSI alone. No synthetic HPD, even after a long wait.
        dp.poll(false); dp.run();
        y700_port_status(1,0); y700_port_status(1,1u<<19);
        for (unsigned i=0;i<40;++i) {dp.poll(); if (dp.pending) dp.run();}
        assert(!dp.online && !dp.guard && !loans.available() && dp.bridge.starts==starts+3);
        omitCallback=true;
        publish();
        dp.poll(); dp.run();
        assert(dp.online && dp.bridge.starts==starts+4);
        // A lost low callback while AUX is busy cannot publish the
        // completed training as a live menu for an absent sink.
        uint8_t low[32];
        memcpy(low,pan,sizeof low);
        low[20]=pin;
        duringTrain=low;
        y700_port_status(1,0); y700_port_status(1,1u<<19);
        publish(); dp.poll(); dp.run();
        assert(!duringTrain && !dp.online && !dp.menu.live.count && dp.pending);
        dp.run();
        assert(!dp.pending && !dp.online && !dp.retry.ticks);
        publish(); dp.poll(); dp.run();
        assert(dp.online && dp.bridge.starts==starts+6);
        // Keep the four timed retries bounded even when the callback
        // never arrived. A new authoritative PAN can restart the link.
        const auto failedAt=dp.bridge.starts;
        dp.bridge.fail=true;
        y700_port_status(1,0); y700_port_status(1,1u<<19);
        publish();
        for (unsigned i=0;i<80;++i) {dp.poll(); if (dp.pending) dp.run();}
        assert(!dp.online && !dp.retry.ticks && dp.retry.attempts==4);
        assert(dp.bridge.starts==failedAt+5);
        dp.bridge.fail=false;
        publish(); dp.poll(); dp.run();
        assert(dp.online && !dp.retry.attempts && dp.bridge.starts==failedAt+6);
        omitCallback=false;
        // The low may even be lost upstream before a sequence was assigned.
        // Only one fresh high arrives. Require a failed link check to retrain.
        dp.bridge.healthy=false;
        publish(); dp.run();
        assert(dp.online && dp.bridge.starts==failedAt+7);
        dp.bridge.healthy=true;
        publish(); dp.run();
        assert(dp.online && dp.bridge.starts==failedAt+7);
    }
    puts("PASS missed HPD low/high, delayed callback, mid-training loss, USB ticket and bounded retries");
    // A nonzero, conflicting payload SVID cannot confirm HPD, even if the
    // header, pin and mux match a live route. Test both delivery paths.
    for (unsigned pin : {3u,4u,5u,6u}) {
        selectPin(pin);
        publish(); dp.run();
        assert(dp.online && y700_dp_current());
        const auto starts=dp.bridge.starts;
        omitCallback=pin>=5;
        pan[18]=2;
        pan[20]|=0x80; // an IRQ cannot rescue an inconsistent report
        publish(); dp.poll(); dp.run();
        assert(!dp.online && !dp.lease.lanes && !loans.available() && !dp.retry.ticks);
        assert(!dp.reports.port.hpd && !dp.reports.port.dp && dp.bridge.starts==starts);
        // An absent copy is allowed, as in the PAN resubscription policy.
        pan[18]=pan[19]=0;
        selectPin(pin);
        publish(); dp.poll(); dp.run();
        assert(dp.online && dp.bridge.starts==starts+1 && y700_dp_current());
        pan[18]=1; pan[19]=0xff;
        omitCallback=false;
    }
    puts("PASS conflicting and absent payload SVID on C/D/E/F, callback and snapshot");
    puts("PASS DP worker IRQ, retry, sleeping hub, silent PAN reset, replug and delayed drain");
}
