// SPDX-License-Identifier: LicenseRef-MITNC-1.1
// Runs actual G130 kernel objects on upstream's host Rig; never accesses hardware.
#include "GpuRig.h"
#include "FcCapabilityPolicy.h"
#include "family_values.inc"
#include <array>
#include <cinttypes>
#include <cstdio>
#include <limits>

static_assert(GpuAbiVersion == 3 && GpuOpenType == 0x41330003);
static_assert(GpuMethodCount == 12 && sizeof(GpuEventCreate) == 16);
static_assert(offsetof(GpuEventCreate, port) == 8 && offsetof(GpuEventCreate, zero) == 12);
using Tags = std::vector<uint32_t>;
static unsigned round_id = 1510;
static constexpr uint64_t initial[] = {0,1,UINT32_MAX,UINT64_C(0x8000000000000000),UINT64_MAX-64};
static constexpr uint64_t delta[] = {1,2,4,7,16};
static void result(const char *name,uint64_t base,uint64_t step,unsigned mode,const char *contract) {
    if (failures) std::exit(1);
    std::printf("{\"round\":%u,\"name\":\"%s/base=%" PRIu64 "/step=%" PRIu64 "/mode=%u\",\"inputs\":{\"base\":\"%" PRIu64 "\",\"step\":\"%" PRIu64 "\",\"mode\":%u},\"status\":\"PASS\",\"expected\":\"%s\",\"actual\":\"%s\",\"scope\":\"host kernel or portable production capability policy only\"}\n",
        ++round_id,name,base,step,mode,base,step,mode,contract,contract);
}
static void capability() {
    // Numeric oracle is independent of the extracted upstream family list.
    constexpr unsigned families[] = {0,999,1001,1002,1003,1004,1005,1006,1007,1008,1009,1999,2001,2002,2003,3001,3002,3003,3004,4001,4002,4003,5001,5002,UINT32_MAX};
    constexpr uint64_t sets[] = {0,1,2,3,4,5,6,7,8,9,10,11,12,13,14,15,16,17,9999,10000,10001,10004,10005,10006,UINT64_MAX};
    for(bool ws:{false,true}) {
        const char *process = ws ? "WindowServer" : "WindowServerHelper";
        CHECK(fc130gpu::compositor(process)==ws);
        CHECK(fc130gpu::supportsXR10(ws)==!ws);
        for(unsigned v:families) {
            bool expected=(v>=1001 && v<=(ws?1003u:1007u)) || v==2001 || v==2002 ||
                (v>=3001&&v<=3003) || (v>=4001&&v<=4002) || v==5001 || v==5002;
            CHECK(fc130gpu::supportsFamily(ws,v,g130Families,1004u,1007u)==expected);
            result("family-query-and-XR10",v,0,ws,expected?"family accepted, XR10 role checked":"family refused, XR10 role checked");
        }
        for(uint64_t set:sets) {
            bool expected=(set<=16 && (!ws || (set!=11 && set!=15 && set!=16))) || (set>=10000 && set<=10005);
            auto query=[&](unsigned v) {return fc130gpu::supportsFamily(ws,v,g130Families,1004u,1007u);};
            CHECK(fc130gpu::supportsFeatureSet(set,query)==expected);
            result("legacy-feature-set-follows-family",set,0,ws,expected?"feature accepted":"feature refused");
        }
    }
}
static void crossing(uint64_t base,uint64_t d,unsigned mode) {
    Rig rig;
    Client a(rig,"producer"),b(rig,"consumer"),invisible(rig,"outsider");
    IOSurfaceSharedEvent *se=Rig::sharedEvent(11,{&a.task,&b.task},base);
    GpuEventCreated invalid{};
    CHECK(invisible.createEvent(11,0,&invalid)==kIOReturnBadArgument);
    CHECK(a.createEvent(11,1,&invalid)==kIOReturnBadArgument);
    const auto ea=a.importEvent(11), eb=b.importEvent(11);
    const auto q=b.queue();
    CHECK(a.slot(ea.value_slot)==base && b.slot(eb.value_slot)==base);
    b.submit(q.handle,{{b.ib(2)},{},{{eb.handle,base+d}}});
    CHECK(!rig.step());
    switch(mode) {
        case 0: se->signal(base+d);break;
        case 1: CHECK(!rig.device.signal(a.c,{ea.handle,base+d}));break;
        case 2: a.submit(a.queue().handle,{{a.ib(1)},{},{},{{ea.handle,base+d}}});break;
        case 3: {auto alias=a.importEvent(11);CHECK(!rig.device.closeHandle(a.c,alias.handle));CHECK(!rig.device.signal(a.c,{ea.handle,base+d}));break;}
    }
    rig.run();
    CHECK(rig.ran==(mode==2?Tags{1,2}:Tags{2}));
    CHECK(b.slot(q.value_slot)==1 && b.slot(eb.value_slot)==base+d && se->completedValue()==base+d);
    CHECK(!rig.device.signal(a.c,{ea.handle,base}));
    CHECK(se->completedValue()==base+d);
    CHECK(b.wait({{eb.handle,base+d}},GpuNow())==kIOReturnBadArgument);
    result("ABI3-cross-client-shared-event",base,d,mode,"authorized cross-client ordering, monotonic signal, import and wait refusals");
}
static void ordered(uint64_t base,uint64_t d,unsigned mode) {
    Rig rig;Client a(rig,"consumer"),b(rig,"producer");
    auto *se=Rig::sharedEvent(1,{&a.task,&b.task},base);
    auto *other=Rig::sharedEvent(2,{&a.task,&b.task},base);
    auto e=a.importEvent(1), o=a.importEvent(2);
    auto p=b.importEvent(1),t=b.importEvent(2);
    auto qa=a.queue(), qb=a.queue();
    auto early=[&](){a.submit(qa.handle,{{a.ib(1)},{},{{e.handle,base+d}}});};
    auto late=[&](){a.submit(qb.handle,{{a.ib(2)},{},{{e.handle,base+2*d},{o.handle,base+d}}});};
    if(mode&1){late();early();}else{early();late();}
    CHECK(!rig.step());
    if(mode&2) CHECK(!rig.device.signal(b.c,{p.handle,base+d}));else se->signal(base+d);
    rig.run();CHECK(rig.ran==Tags{1} && a.slot(qa.value_slot)==1 && a.slot(qb.value_slot)==0);
    if(mode&1) {
        other->signal(base+d);rig.run();CHECK(rig.ran==Tags{1});
        se->signal(base+2*d);
    } else {
        se->signal(base+2*d);rig.run();CHECK(rig.ran==Tags{1});
        CHECK(!rig.device.signal(b.c,{t.handle,base+d}));
    }
    rig.run();CHECK((rig.ran==Tags{1,2}) && a.slot(qb.value_slot)==1 && a.slot(e.value_slot)==base+2*d && a.slot(o.value_slot)==base+d);
    result("ABI3-multi-event-two-queue-order",base,d,mode,"lower wait runs first, both higher dependencies required");
}
static void abandoned(uint64_t base,uint64_t d,unsigned mode) {
    Rig rig;Client successor(rig,"successor");
    auto *se=Rig::sharedEvent(77,{&successor.task},base);
    {
        Client a(rig,"departing");
        se->visible.insert(&a.task);
        auto e=a.importEvent(77);auto q=a.queue();
        a.submit(q.handle,{{a.ib(1)},{},{{e.handle,base+d}}});
        CHECK(se->pendingCount()==1 && !rig.step());
        if(mode&1){auto alias=a.importEvent(77);CHECK(!rig.device.closeHandle(a.c,alias.handle));}
        if(mode&2) CHECK(!rig.device.closeHandle(a.c,e.handle));
        a.quit();rig.run();
    }
    CHECK(se->references==2 && rig.accelerator.refs==2);
    se->signal(base+d);rig.settle();
    CHECK(se->references==1 && rig.accelerator.refs==1 && rig.ran.empty());
    auto fresh=successor.importEvent(77);
    CHECK(successor.slot(fresh.value_slot)==base+d);
    result("ABI3-abandoned-callback-reimport",base,d,mode,"late callback frees old reference and successor observes value");
}
static void refused(uint64_t base,uint64_t d,unsigned mode) {
    Rig rig;Client a(rig,"client");auto q=a.queue();
    auto *se=Rig::sharedEvent(1,{&a.task},base);
    auto e=a.importEvent(1);
    auto *doneShared=Rig::sharedEvent(2,{&a.task},base);
    auto done=(mode&1)?a.importEvent(2):a.event(base);
    IOSurfaceSharedEventListener::singleton().fail_notify=true;
    a.submit(q.handle,{{a.ib(1)},{},{{e.handle,base+d}},{{done.handle,base+d}}});
    a.submit(q.handle,{{a.ib(2)}});
    rig.run();
    CHECK(rig.ran==Tags{2} && a.slot(q.fault_slot)==1 && a.slot(q.value_slot)==2 && a.slot(done.value_slot)==base+d && a.slot(e.value_slot)==base);
    if(mode&1) CHECK(doneShared->completedValue()==base+d);
    IOSurfaceSharedEventListener::singleton().fail_notify=false;
    a.submit(q.handle,{{a.ib(3)},{},{{e.handle,base+d}}});
    CHECK(!rig.step());
    if(mode&2)se->signal(base+d);else CHECK(!rig.device.signal(a.c,{e.handle,base+d}));
    rig.run();
    CHECK((rig.ran==Tags{2,3}) && a.slot(q.fault_slot)==1 && a.slot(q.value_slot)==3);
    result("ABI3-callback-allocation-failure-queue-recovery",base,d,mode,"failed job never runs but retires and later queue recovers");
}
int main() {
    std::setvbuf(stdout,nullptr,_IONBF,0);
    capability();
    for(auto test:{crossing,ordered,abandoned,refused})
        for(uint64_t base:initial)for(uint64_t d:delta)for(unsigned mode=0;mode<4;++mode){
            test(base,d,mode);
            // Every Rig has been destroyed; tear down its host scheduler workers.
            HostShutdown();
            if(failures)return 1;
        }
    CHECK(round_id==2010);
    return failures!=0;
}
