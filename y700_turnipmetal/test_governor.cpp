// SPDX-License-Identifier: LicenseRef-MITNC-1.0
#include "Registered.inc"
#include "performance.hpp"

using namespace registered_callbacks;

// reportMemory subtracts the caller's CPU0, so a shifted pair would still pass.
// The pinned c5dee36 Sm8750BandwidthVotes ignores clients beyond slot 2.
static_assert(SM8750_BANDWIDTH_CPU0 == 1 && SM8750_BANDWIDTH_CPU1 == 2 && SM8750_BANDWIDTH_USERS == 3,
              "TM03 thermal requires the v0.15 bandwidth ABI");

namespace defaults {
void nanoseconds_to_absolutetime(uint64_t ns,uint64_t *ticks) { *ticks=ns/1000; }
#include "Defaults.inc"
}

struct Poll {
    scmi::Domain (&domains)[2] = schedState.domains;
    scmi::Channel channel;
    bool fastSwitchReady=true, taskDemand=true, lowPower=false;
    int cap0=0, cap1=0, fixed0=0, fixed1=0, saved[2]{-1,-1}, applied[2]{-1,-1};
#include "Scale.inc"
};

#include "test_publication.inc"

struct Lifecycle : Poll {
    bool disconnect=false;
    uint64_t waitedUntil=0;
    static constexpr uint64_t NSEC_PER_MSEC=1000000;
    static void nanoseconds_to_absolutetime(uint64_t ns,uint64_t *ticks) { *ticks=ns/1000; }
    void clock_delay_until(uint64_t deadline) {
        CHECK(!schedState.callbackState && !schedState.fcLock[0]->held);
        waitedUntil=deadline;
        if (clockNow<deadline) clockNow=deadline;
        if (disconnect) schedState.fcSet[0].chan=nullptr;
    }
    // Stop and initial boot publish without a domain guard, exclusively
    // while callbacks are unregistered. Keep the locked vote checks intact.
    static void setFrequency(unsigned d,uint32_t khz) {
        CHECK(!schedState.callbackState && !installed.csw);
        schedState.curKhz[d]=khz;
    }
#include "Lifecycle.inc"
};

static void restoredSpacing(bool disconnect) {
    TestDomain hw;
    defaults::apply();
    Lifecycle service;
    auto &ds=schedState.sched[0];
    const auto old=installed;
    ds.lastUpdate=clockNow=600000;
    ds.nextLevel=hw.mmio=3;
    service.saved[0]=0;
    service.disconnect=disconnect;
    unregisterPerfcontrol();
    service.restore();
    CHECK(service.waitedUntil==600045 && clockNow==600045);
    CHECK(hw.mmio==(disconnect ? 3 : 0) && ds.lastUpdate==(disconnect ? 600000 : clockNow));
    schedState.fcSet[0].chan=&hw.mmio;
    CHECK(scmi::fastLevelGet(schedState.fcSet[0],service.domains[0],service.saved[0]));
    service.restart(0);
    registerPerfcontrol();
    CHECK(ds.nextLevel==hw.mmio && ds.rateLimitAbs==45 && tracker.base==600045);
    governor::ThreadLoad hot{clockNow,governor::kUtilOne,governor::kUtilOne,0,0};
    perfcontrol_thread_data worker{PERFCONTROL_CLASS_UI,&hot};
    tracker.contextSwitch(0,clockNow,nullptr,&hot,kPerfOpps[ds.nextLevel],kPerfOpps[15]);
    clockNow+=44;
    old.state_update(QUANTUM_EXPIRY,0,tracker.base,0,&worker,nullptr);
    CHECK(hw.mmio==(disconnect ? 3 : 0));
    installed.state_update(QUANTUM_EXPIRY,0,clockNow,0,&worker,nullptr);
    CHECK(hw.mmio==(disconnect ? 15 : 0));
    ++clockNow;
    installed.state_update(QUANTUM_EXPIRY,0,clockNow,0,&worker,nullptr);
    CHECK(hw.mmio==15 && ds.lastUpdate==(disconnect ? 600089 : 600090));
}

static bool lostDemand(bool boost, bool poll) {
    TestDomain hw;
    defaults::apply();
    auto &ds = schedState.sched[0];
    const unsigned start = boost ? 10 : 15;
    hw.mmio=ds.nextLevel=start;
    ds.lastUpdate=100000;
    schedState.domainMask[0]=3;
    schedState.sched[1].maxLevel=0;
    schedState.curKhz[0]=kPerfOpps[start];
    memoryPeak[0]=governor::memoryKbps(0,kPerfOpps[start]);
    clockNow=100100;
    beforeGuard = boost ? +[] {
        clockNow+=2000;
        boostInputNow();
    } : +[] {
        clockNow+=2000;
        governor::ThreadLoad hot{clockNow,governor::kUtilOne,governor::kUtilOne,0,0};
        perfcontrol_thread_data peer{PERFCONTROL_CLASS_NONUI,&hot};
        installed.csw(CONTEXT_SWITCH,1,clockNow,0,nullptr,&peer,nullptr,nullptr);
    };
    if (poll) {
        Poll service;
        service.scaleCpu(0,15,0,clockNow,false);
    } else installed.csw(CONTEXT_SWITCH,0,clockNow,0,nullptr,nullptr,nullptr,nullptr);
    CHECK(!beforeGuard);
    std::fprintf(stderr,"%s blocked drop, %s: OPP %u -> %u\n",poll ? "poll" : "csw",
                 boost ? "boost" : "busy sibling",start,hw.mmio);
    return hw.mmio!=start || ds.lastUpdate!=100000 || schedState.levelChanges[0]!=0 ||
           memoryPeak[0]!=governor::memoryKbps(0,kPerfOpps[start]);
}

static void interruptedIdleDrop() {
    TestDomain hw;
    defaults::apply();
    auto &ds=schedState.sched[0];
    schedState.domainMask[0]=3;
    ds.nextLevel=hw.mmio=7;
    schedState.curKhz[0]=kPerfOpps[7];
    ds.lastUpdate=100000;
    clockNow=100100;
    beforeGuard=[] {
        // A peer can invalidate the all-idle exception without needing a
        // higher OPP or taking the domain lock for its own context switch.
        clockNow+=100;
        governor::ThreadLoad light{clockNow,1,1,0,0};
        perfcontrol_thread_data peer{PERFCONTROL_CLASS_BACKGROUND,&light};
        installed.csw(CONTEXT_SWITCH,1,clockNow,0,nullptr,&peer,nullptr,nullptr);
    };
    installed.csw(CONTEXT_SWITCH,0,clockNow,0,nullptr,nullptr,nullptr,nullptr);
    CHECK(!beforeGuard && tracker.anyCoreRunning(2) && ds.lastUpdate==100000 && hw.mmio==7);
    Poll poll;
    poll.scaleCpu(0,15,0,clockNow=100999,false);
    CHECK(hw.mmio==7 && !schedState.levelChanges[0]);
    CHECK(!(schedState.demandFlags[0] & DemandSample::writing));
    poll.scaleCpu(0,15,0,clockNow=101000,false);
    CHECK(!hw.mmio && schedState.levelChanges[0]==1 && ds.lastUpdate==clockNow);
}

static unsigned handoff(int cls, bool activeDrop) {
    TestDomain hw;
    defaults::apply();
    governor::ThreadLoad a{50000,governor::kUtilOne/32,governor::kUtilOne/32,0,0}, b=a, bg=a;
    perfcontrol_thread_data idle{PERFCONTROL_CLASS_IDLE,nullptr}, first{cls,&a}, second{cls,&b};
    perfcontrol_thread_data background{PERFCONTROL_CLASS_BACKGROUND,&bg};
    clockNow=105000;
    installed.csw(CONTEXT_SWITCH,0,clockNow,0,&idle,&first,nullptr,nullptr);
    installed.csw(CONTEXT_SWITCH,0,clockNow+=100,0,&first,&second,nullptr,nullptr);
    installed.csw(CONTEXT_SWITCH,0,clockNow+=100,0,&second,&first,nullptr,nullptr);
    if (activeDrop) {
        CHECK(hw.mmio==7);
        installed.csw(CONTEXT_SWITCH,0,clockNow+=200,0,&first,&background,nullptr,nullptr);
    }
    return hw.mmio;
}

static void policyBounds() {
    TestDomain hw;
    defaults::apply();
    perfcontrol_thread_data thread{};
    for (int mode : {0,1,2}) {
        interactiveFloorMode=mode;
        CHECK(!interactiveFloorEligible(nullptr));
        for (int cls=1;cls<=9;++cls) {
            thread.perfctl_class=cls;
            const bool eligible = mode==1 ? (cls==3 || cls>=7) : mode==2 && cls!=1 && cls!=4 && cls!=5;
            CHECK(interactiveFloorEligible(&thread)==eligible);
        }
    }
    defaults::apply();
    auto &ds=schedState.sched[0];
    CHECK(ds.rateLimitAbs==45 && !ds.upRateLimitAbs && ds.downRateLimitAbs==1000);
    ds.nextLevel=7;
    hw.mmio=7;
    ds.lastUpdate=100000;
    auto execute = [&](unsigned target, uint64_t t, bool idle=false) {
        clockNow=t;
        FcGuard guard(schedState.fcLock[0]);
        return ds.commitFast(schedState.fcSet[0],schedState.domains[0],target,
                             mach_absolute_time,governor::FastRequest::Demand,idle);
    };
    CHECK(execute(0,99999,true)==-1 && execute(0,100044,true)==-1 && hw.mmio==7);
    CHECK(execute(0,100045,true)==0 && hw.mmio==0);
    CHECK(execute(7,100089)==-1 && execute(7,100090)==7);
    CHECK(execute(3,101089)==-1 && execute(3,101090)==3);
    ds.upRateLimitAbs=300;
    CHECK(execute(15,101389)==-1);
    ds.maxLevel=6; // the poll tightened the limit while a rise was waiting
    CHECK(execute(15,101390)==6 && hw.mmio==6);
    ds.downRateLimitAbs=1;
    CHECK(execute(1,101434)==-1 && execute(1,101435)==1);
    {
        FcGuard guard(schedState.fcLock[0]);
        clockNow=102500;
        ds.maxLevel=0;
        CHECK(ds.commitFast(schedState.fcSet[0],schedState.domains[0],15,
                            mach_absolute_time,governor::FastRequest::RiseOnly)==-1);
        CHECK(hw.mmio==1 && ds.lastUpdate==101435);
        ds.maxLevel=6;
    }
    ds.lastUpdate=UINT64_MAX-4;
    CHECK(execute(6,5)==-1 && hw.mmio==1);
}

static void ceilings() {
    TestDomain hw;
    defaults::apply();
    Poll service;
    clockNow=600000;
    unsigned cases=0;
    auto test = [&](const Caps &caps) {
        service.cap0=caps[0];
        service.cap1=caps[1];
        for (unsigned d=0;d<2;++d) for (bool low : {false,true}) for (unsigned hot=0;hot<16;++hot) {
            const auto &dom=service.domains[d];
            service.lowPower=low;
            auto &ds=schedState.sched[d];
            auto &word=d ? hw.mmio1 : hw.mmio;
            ds.nextLevel=word=15;
            ds.lastUpdate=clockNow;
            schedState.curKhz[d]=dom.levels[15].khz;
            unsigned want=hot;
            while (want && ((caps[d] && dom.levels[want].khz>unsigned(caps[d])) ||
                            (low && dom.levels[want].khz>2400000))) --want;
            service.scaleCpu(d,hot,15-hot,clockNow,false);
            CHECK(ds.maxLevel==want && ds.nextLevel==want && word==want);
            if (want<15) CHECK(memoryPeak[d]==governor::memoryKbps(d,dom.levels[want].khz));
            ++cases;
        }
    };
    for (const auto &v : limits) test(v);
    for (const auto &v : soc::table) test(v);
    CHECK(cases==1152);
    service.lowPower=false;
    service.cap0=0;
    cpuMode=1;
    service.fixed0=kPerfOpps[3];
    auto &ds=schedState.sched[0];
    ds.nextLevel=hw.mmio=15;
    ds.lastUpdate=clockNow;
    service.scaleCpu(0,15,0,++clockNow,false);
    CHECK(ds.maxLevel==3 && hw.mmio==15); // a fixed target is not an emergency clamp
    service.scaleCpu(0,15,0,++clockNow,true);
    CHECK(hw.mmio==0 && ds.maxLevel==0 && ds.nextLevel==0);
    cpuMode=2;
    std::puts("PASS 1152 policy/LPM/thermal cap intersections and critical/fixed separation");
}

static void stopWhileWaiting(bool noIpi) {
    TestDomain hw;
    defaults::apply();
    Dispatch dispatch;
    remoteCpu=&dispatch;
    dispatch.skipIpi=noIpi;
    const auto old=installed;
    auto &ds=schedState.sched[0];
    ds.nextLevel=hw.mmio=15;
    ds.lastUpdate=700000;
    clockNow=700045;
    {
        std::lock_guard<std::mutex> irq(dispatch.irq);
        std::unique_lock<std::mutex> callback(dispatch.callback);
        beforeGuard=[] { remoteCpu->startStop(); };
        old.csw(CONTEXT_SWITCH,0,clockNow,0,nullptr,nullptr,nullptr,nullptr);
        CHECK(!beforeGuard && !installed.csw && !installed.state_update && hw.mmio==15);
        CHECK(dispatch.stop.wait_for(std::chrono::seconds(0))==std::future_status::timeout);
        callback.unlock();
        if (noIpi) dispatch.stop.wait();
    }
    dispatch.stop.get();
    remoteCpu=nullptr;
    CHECK(!schedState.callbackState && dispatch.slept==noIpi && ds.lastUpdate==700000);
    // Restart without zeroing the shared scheduler state. Firmware spacing
    // continues from the last completed write, not from callback registration.
    clockNow=701000;
    tracker={};
    tracker.halfLife=32000;
    tracker.base=clockNow;
    ds.nextLevel=hw.mmio=0;
    registerPerfcontrol();
    CHECK(ds.lastUpdate==700000);
    governor::ThreadLoad hot{clockNow,governor::kUtilOne,governor::kUtilOne,0,0};
    perfcontrol_thread_data active{PERFCONTROL_CLASS_UI,&hot};
    tracker.contextSwitch(0,clockNow,nullptr,&hot,kPerfOpps[0],kPerfOpps[15]);
    clockNow+=50;
    old.state_update(QUANTUM_EXPIRY,0,tracker.base,0,&active,nullptr);
    CHECK(!hw.mmio && ds.lastUpdate==700000);
    installed.state_update(QUANTUM_EXPIRY,0,clockNow,0,&active,nullptr);
    CHECK(hw.mmio==15 && ds.lastUpdate==clockNow);
}

static void waitingRise(bool cap) {
    TestDomain hw;
    defaults::apply();
    auto &ds=schedState.sched[0];
    ds.nextLevel=hw.mmio=0;
    ds.lastUpdate=100000;
    schedState.domainMask[0]=3;
    schedState.curKhz[0]=kPerfOpps[0];
    clockNow=101000;
    beforeGuard = cap ? +[] {
        Poll poll;
        clockNow+=100;
        poll.scaleCpu(0,3,12,clockNow,false);
        clockNow+=2000;
    } : +[] {
        clockNow+=100;
        governor::ThreadLoad hot{clockNow,governor::kUtilOne,governor::kUtilOne,0,0};
        perfcontrol_thread_data peer{PERFCONTROL_CLASS_NONUI,&hot};
        installed.csw(CONTEXT_SWITCH,1,clockNow,0,nullptr,&peer,nullptr,nullptr);
        clockNow+=2000;
    };
    unsigned load = cap ? governor::kUtilOne : governor::kUtilOne/4;
    governor::ThreadLoad thread{clockNow,load,load,0,0};
    perfcontrol_thread_data first{PERFCONTROL_CLASS_NONUI,&thread};
    installed.csw(CONTEXT_SWITCH,0,clockNow,0,nullptr,&first,nullptr,nullptr);
    const auto want=cap ? 3u : 15u;
    std::fprintf(stderr,"queued rise after %s wanted %u actual %u\n",cap ? "tighter thermal cap":"peer moved to maximum",want,hw.mmio);
    CHECK(!beforeGuard && hw.mmio==want && ds.nextLevel==want && ds.maxLevel==want);
    CHECK(memoryPeak[0]==governor::memoryKbps(0,kPerfOpps[want]));
}
int main() {
    registeredTests();
    restoredSpacing(true);
    restoredSpacing(false);
    waitingRise(false);
    waitingRise(true);
    publicationOrder();
    policyBounds();
    ceilings();
    stopWhileWaiting(false);
    stopWhileWaiting(true);
    interruptedIdleDrop();
    const bool busyLost=lostDemand(false,false), boostLost=lostDemand(true,false);
    const bool pollLost=lostDemand(false,true), pollBoostLost=lostDemand(true,true);
    const auto worker=handoff(PERFCONTROL_CLASS_NONUI,false);
    const auto active=handoff(PERFCONTROL_CLASS_UI,true);
    std::fprintf(stderr,"NONUI handoffs OPP %u, UI to background after 200 us OPP %u\n",worker,active);
    CHECK(!busyLost && !boostLost && !pollLost && !pollBoostLost);
    CHECK(worker==0 && active==7);
    std::puts("PASS registered scheduler handoffs and active lowering");
}
