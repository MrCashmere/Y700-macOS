// SPDX-License-Identifier: LicenseRef-MITNC-1.0
// Events landing inside a speculative drop, under the real domain guard.
namespace {
bool inputEvent, partialLoad;
unsigned waitUs;
std::future<void> pending;
std::promise<bool> queued;

void publishPeer() {
    if (inputEvent) {
        boostInputNow();
    } else {
        governor::ThreadLoad hot{clockNow,governor::kUtilOne,governor::kUtilOne,0,0};
        if (partialLoad) {
            hot.util=governor::kUtilOne*13/16;
            hot.fiUtil=governor::kUtilOne/32;
        }
        perfcontrol_thread_data peer{PERFCONTROL_CLASS_NONUI,&hot};
        installed.csw(CONTEXT_SWITCH,1,clockNow,0,nullptr,&peer,nullptr,nullptr);
    }
}

void asyncPeer() {
    queued=std::promise<bool>();
    beforeGuard=[] { queued.set_value(true); };
    afterGuard=[] { clockNow+=waitUs; };
    pending=std::async(std::launch::async,[] {
        publishPeer();
        if (beforeGuard) queued.set_value(false);
    });
    if (!queued.get_future().get()) {
        pending.get();
        beforeGuard=afterGuard=nullptr;
    }
}

void overlapWrite() {
    asyncPeer();
    CHECK(pending.valid());  // the publisher must wait for the register write
}

bool contended(bool poll, bool boost, unsigned afterCommit) {
    TestDomain hw;
    defaults::apply();
    auto &ds=schedState.sched[0];
    const unsigned start=boost ? 10 : 15;
    schedState.domainMask[0]=3;
    schedState.sched[1].maxLevel=0;
    ds.nextLevel=hw.mmio=start;
    ds.lastUpdate=100000;
    schedState.curKhz[0]=kPerfOpps[start];
    memoryPeak[0]=governor::memoryKbps(0,kPerfOpps[start]);
    clockNow=102000;
    inputEvent=boost;
    waitUs=afterCommit;
    afterSample=[] {
        CHECK(schedState.fcLock[0]->held);
        if (waitUs) beforeWrite=overlapWrite;
        else publishPeer();
    };
    if (poll) {
        Poll service;
        service.scaleCpu(0,15,0,clockNow,false);
    } else installed.csw(CONTEXT_SWITCH,0,clockNow,0,nullptr,nullptr,nullptr,nullptr);
    if (afterCommit) pending.get();
    CHECK(!afterSample && !beforeWrite && !afterGuard && !beforeGuard);
    CHECK(!(schedState.demandFlags[0] & DemandSample::writing));
    const unsigned want=afterCommit==44 ? 0 : partialLoad ? 1 : start;
    const unsigned writes=afterCommit ? (afterCommit==44 ? 1 : 2) : 0;
    std::fprintf(stderr,"%s %s post-sample wait %u us: OPP %u -> %u, expected %u\n",
                 poll ? "poll" : "csw",boost ? "boost" : partialLoad ? "partial" : "peer",afterCommit,start,hw.mmio,want);
    return ds.nextLevel==want && hw.mmio==want && schedState.levelChanges[0]==writes &&
           ds.lastUpdate==(afterCommit ? (writes==1 ? 102000 : clockNow) : 100000) &&
           memoryPeak[0]==governor::memoryKbps(0,kPerfOpps[want]);
}

void dropFailure(bool poll) {
    TestDomain hw;
    defaults::apply();
    Poll service;
    auto &ds=schedState.sched[0];
    ds.nextLevel=hw.mmio=15;
    schedState.curKhz[0]=kPerfOpps[15];
    schedState.domainMask[0]=3;
    ds.lastUpdate=100000;
    clockNow=102000;
    afterSample=[] { beforeWrite=[] { schedState.fcSet[0].chan=nullptr; }; };
    if (poll) service.scaleCpu(0,15,0,clockNow,false);
    else installed.csw(CONTEXT_SWITCH,0,clockNow,0,nullptr,nullptr,nullptr,nullptr);
    CHECK(!afterSample && !beforeWrite && !schedState.fcSet[0].ready());
    CHECK(hw.mmio==15 && ds.nextLevel==15 && ds.lastUpdate==100000 && !schedState.levelChanges[0]);
    CHECK(!(schedState.demandFlags[0] & DemandSample::writing));
    schedState.fcSet[0].chan=&hw.mmio;
    // A peer must not be able to cancel a mandatory thermal clamp.
    inputEvent=false;
    waitUs=0;
    afterSample=asyncPeer;
    service.scaleCpu(0,3,12,clockNow,false);
    if (pending.valid()) pending.get();
    CHECK(!afterSample && hw.mmio==3 && ds.maxLevel==3 && ds.nextLevel==3);
    CHECK(ds.lastUpdate==clockNow && schedState.levelChanges[0]==1);
}

bool relaxCeiling(bool boost) {
    TestDomain hw;
    defaults::apply();
    Poll service;
    auto &ds=schedState.sched[0];
    schedState.domainMask[0]=3;
    schedState.sched[1].maxLevel=0;
    ds.maxLevel=ds.nextLevel=hw.mmio=scmi::fastestAtMost(service.domains[0],limits[Still][0]);
    CHECK(hw.mmio==6);
    schedState.curKhz[0]=kPerfOpps[6];
    memoryPeak[0]=governor::memoryKbps(0,kPerfOpps[6]);
    ds.lastUpdate=100000;
    clockNow=102000;
    service.cap0=limits[Interactive][0];
    inputEvent=boost;
    waitUs=0;
    afterSample=asyncPeer;
    service.scaleCpu(0,15,0,clockNow,false);
    if (pending.valid()) pending.get();
    CHECK(!afterSample && !beforeGuard && !afterGuard && ds.maxLevel==13);
    const unsigned want=boost ? 10 : 13;
    std::fprintf(stderr,"Still to Interactive, %s: OPP %u, expected %u\n",boost ? "boost" : "peer",hw.mmio,want);
    return hw.mmio==want && ds.nextLevel==want && ds.lastUpdate==clockNow && schedState.levelChanges[0]==1 &&
           schedState.curKhz[0]==kPerfOpps[want] && memoryPeak[0]==governor::memoryKbps(0,kPerfOpps[want]);
}

void publicationOrder() {
    for (unsigned wait : {0,44,45}) {
        bool ok=true;
        for (bool poll : {false,true}) for (bool boost : {false,true}) ok &= contended(poll,boost,wait);
        CHECK(ok);
    }
    partialLoad=true;
    for (bool poll : {false,true}) CHECK(contended(poll,false,45));
    partialLoad=false;
    const bool loaded=relaxCeiling(false), boosted=relaxCeiling(true);
    CHECK(loaded && boosted);
    dropFailure(false);
    dropFailure(true);
    for (unsigned delay : {44,45}) {
        TestDomain hw;
        defaults::apply();
        auto &other=schedState.sched[1];
        other.lastUpdate=clockNow=300000;
        waitUs=delay;
        beforeGuard=[] { clockNow+=waitUs; };
        boostInputNow();
        CHECK(!beforeGuard && hw.mmio==10);
        CHECK(hw.mmio1==(delay==44 ? 0 : scmi::slowestAtLeast(schedState.domains[1],
                                                            governor::kInputBoostFloorPrimeKhz)));
    }
    std::puts("PASS two-domain boost time, 14 post-sample and mid-write interleavings, 2 cap relaxations");
}
}
