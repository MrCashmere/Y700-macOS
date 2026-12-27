// SPDX-License-Identifier: BSD-2-Clause-Patent
// Model the ordered, asynchronous PM requests. No IOKit calls on the host.
#include <atomic>
#include <cassert>
#include <cstdio>
#include <cstring>
#include <mutex>
#include <thread>
#include <vector>
#include "PanReconnect.h"
#include "DockRoute.h"
#include "DockInputs.inc"
#include "UsbRoute.h"
#include "DataView.h"
#include "Y700Supply.h"
#include "ppm.inc"
constexpr bool kOSBooleanTrue=true, kOSBooleanFalse=false;
#include "manager.inc"

using IOPMDriverAssertionID=uint64_t;
constexpr unsigned kIOPMDriverAssertionPreventSystemIdleSleepBit=2, kIOPMDriverAssertionLevelOn=255;
constexpr int kIOReturnSuccess=0;
struct Root;
struct IOService { static Root *getPMRootDomain(); };
using IOLock=std::mutex;
static thread_local bool locked, scanning;
static IOLock gate;
static IOLock *snapshotLock;
static IOService service;
struct { IOService *service; IOLock *lock; bool wake; } runtime{&service,&gate,false};
void IOLockLock(IOLock *l) { assert(!locked && l==&gate); l->lock(); locked=true; }
bool IOLockTryLock(IOLock *l) { assert(!locked && l==&gate); return locked=l->try_lock(); }
void IOLockUnlock(IOLock *l) { assert(locked && l==&gate); locked=false; l->unlock(); }
void IOLockWakeup(IOLock *l,void *w,bool one) {
    assert(locked && l==&gate && w==&runtime.wake && runtime.wake && one);
}
#include "signal.inc"

struct Root {
    unsigned creates=0, releases=0;
    bool present=true, failCreate=false, failRelease=false;
    void (*onCreate)()=nullptr, (*onRelease)()=nullptr;
    uint64_t active=0, next=0x100000000;
    std::vector<std::pair<bool,uint64_t>> queue;
    uint64_t createPMAssertion(unsigned flags,unsigned level,IOService *owner,const char *reason) {
        assert(!locked && !scanning && flags==2 && level==255 && owner==&service && *reason);
        ++creates;
        if (failCreate) return 0;
        queue.emplace_back(true,++next);
        if (onCreate) onCreate();
        return next;
    }
    int releasePMAssertion(uint64_t id) {
        assert(id && !locked && !scanning);
        ++releases;
        if (failRelease) return -1;
        queue.emplace_back(false,id);
        if (onRelease) onRelease();
        return 0;
    }
    void flush() {
        for (auto [create,id]:queue) {
            if (create) { assert(!active); active=id; }
            else { assert(active==id); active=0; }
        }
        queue.clear();
    }
} root;
Root *IOService::getPMRootDomain() { assert(!locked && !scanning); return root.present ? &root : nullptr; }
#include "DockIdle.inc"

static void change(unsigned source,bool active) {
    scanning=true;
    y700_dock_activity(source,active);
    scanning=false;
}
static void step(bool want) {
    syncDockIdle();
    root.flush();
    assert(bool(root.active)==want);
}
#include "test_pd_ports.inc"

struct PortLog : Manager {
    PortView v{};
    bool ready=false, first=true, ucsiOn=true;
    char line[400], lastLine[400]="";
#include "history.inc"
    Sm8750UsbcObservation sample{};
    unsigned lines=0, roles=0, pause=0;
    void note(const char *fmt,...) {
        lines+=!strcmp(fmt,"port: %s");
        roles+=!strncmp(fmt,"role: ",6);
    }
    void sm8750_usbc_observation(Sm8750UsbcObservation *o) { *o=sample; now+=pause; }
    void read(const Sm8750UsbcObservation &o,unsigned afterCopy=0) {
        sample=o;
        pause=afterCopy;
#include "port-view.inc"
        if (ready) presence=UsbcPresence::next(presence,true,w.ucsi.connected);
        const bool published=true;
#include "r3.inc"
        assert(guard==bool(y700_dock_users()&DockLoan));
        assert(hostRole==bool(y700_dock_users()&DockRole));
    }
};

static int portLog() {
    for (unsigned id:{1u,2u}) {
        Sm8750ChargeContract c{};
        c.linked=c.initialized=c.status_valid=1;
        c.connector=id;
        c.seq=c.generation=1;
        c.version=0x200;
        c.updated_ms=1000;
        c.status_bytes=9;
        sm8750_contract_put32(c.status_raw,0x40390000);
        auto host=y700_data_view(&c,true,c.updated_ms);
        c.status_valid=0;
        auto gap=y700_data_view(&c,true,c.updated_ms);
        for (unsigned end:{0u,1u,2u,3u}) {
            PortLog loss;
            loss.now=host.expires_ms-1;
            loss.read(host);
            loss.read(gap);
            assert(loss.lines==1 && loss.summaries==2 && !loss.hostRole);
            auto lost=gap;
            if (end==0) loss.now=host.expires_ms+1;
            if (end==1) lost.ready=0;
            if (end==2) lost.connector=3-id;
            if (end==3) ++lost.generation;
            loss.read(lost);
            assert(loss.lines==2 && loss.summaries==2+(end==3) && !loss.releases);
        }
        PortLog p;
        p.read({});
        assert(p.lines==1 && p.summaries==1);
        p.read(host);
        const auto due=p.rs.deadline();
        p.read(gap);
        assert(!p.hostRole && p.session.host && p.summaries==3 && !p.guard);
        ++host.seq;
        p.read(host);
        assert(p.hostRole && p.summaries==4 && p.lines==2 && p.roles==2 && p.rs.deadline()==due);
        p.now=due-1;
        p.read(host,2); // role revoked during this pass, still before debounce at entry
        assert(!p.domains && !p.releases);
        auto device=host;
        ++device.seq;
        sm8750_contract_put32(device.status,0x202b0004);
        p.read(device);
        assert(!p.hostRole && !p.rs.deadline() && !p.releases);
        PortLog q;
        q.read(host);
        q.presence=UsbcPresence::next(q.presence,true,false);
        q.now=host.expires_ms;
        q.read(host,1); // a replug and a same-key refresh across expiry
        assert(q.session.detaches==1 && q.rs.deadline()==host.expires_ms+q.rs.debounceMs);
        ++host.seq;
        host.updated_ms=q.now;
        host.expires_ms=q.now+Y7UsbFreshMs;
        q.now=q.rs.deadline();
        q.read(host);
        assert(q.guard && q.releases==1);
        q.unplug();
    }
    puts("PASS both port logs, unchanged publications, entry-time debounce and merged replug");
    return 0;
}

int main(int argc,char **argv) {
    if (argc==2) {
        if (!strcmp(argv[1],"port-log")) return portLog();
        if (!strcmp(argv[1],"pd-ports")) return pdPorts();
        const bool early=!strcmp(argv[1],"stop-before-channel");
        assert(early || !strcmp(argv[1],"stop-before-register"));
        change(DockRole,true);
        if (!early) snapshotLock=&gate;
        dockStop();
        snapshotLock=&gate;
        dockRegister();
        step(false);
        assert(!root.creates);
        return 0;
    }
    Manager m;
    // The dual-port owner masks non-USB UFP on a pure PD sink.
    m.w.ucsiReady=m.w.ucsi.valid=m.w.ucsi.connected=true;
    m.w.ucsi.partnerType=m.w.ucsi.partnerFlags=0;
    char line[512];
    m.publishPort(&m,true,m.w,portView(m.w),m.rs,line,sizeof line);
    assert(!m.hostRole && !y700_dock_users());
    m.pass(Role::device);
    assert(!y700_dock_users());
    step(false);
    change(DockDisplay,true); // published before registration, no lock yet
    step(false);
    snapshotLock=&gate;
    dockRegister();
    assert(runtime.wake);
    runtime.wake=false;
    IOLockLock(&gate);
    std::thread blocked([] { change(DockDisplay,false); change(DockDisplay,true); });
    blocked.join();
    assert(!runtime.wake);
    IOLockUnlock(&gate);
    root.present=false;
    step(false);
    root.present=true;
    root.failCreate=true;
    step(false);
    root.failCreate=false;
    step(true); // same inputs, no new wake
    const auto first=root.active;
    for (int i=0;i<10;++i) { change(DockDisplay,true); step(true); }
    assert(!runtime.wake && root.creates==2 && !root.releases);
    m.host();
    assert(runtime.wake && m.guard && y700_dock_users()==(DockRole|DockLoan|DockDisplay));
    change(DockDisplay,false);
    m.pass(Role::none,false);
    assert(m.guard && !m.hostRole && y700_dock_users()==DockLoan);
    step(true);
    assert(root.active==first);
    m.unplug();
    assert(!m.guard && !y700_dock_users());
    root.present=false;
    step(true);
    root.present=true;
    root.failRelease=true;
    step(true);
    change(DockDisplay,true);
    step(true);
    assert(root.active==first && root.releases==1 && root.creates==2);
    root.failRelease=false;
    change(DockDisplay,false);
    root.onRelease=[] { change(DockDisplay,true); };
    syncDockIdle();
    root.onRelease=nullptr;
    step(true);
    assert(root.active!=first && root.releases==2 && root.creates==3);
    change(DockDisplay,false);
    step(false);
    step(false);
    assert(root.releases==3);
    Manager failed;
    failed.up=false;
    failed.requestHost();
    assert(!failed.guard && y700_dock_users()==DockRole);
    failed.unplug();
    step(false);
    for (unsigned pin:{3,4,5,6}) for (bool high:{false,true}) {
        change(DockDisplay,true);
        step(true);
        const auto prior=root.releases;
        const auto latest=publishPan(pin,high);
        change(DockDisplay,false);
        const bool hold=high || pin%2==0;
        step(hold);
        assert(root.releases==prior+!hold);
        y700_dock_activity(DockDisplay,false,latest.sequence);
        step(false);
        assert(root.releases==prior+1);
        change(DockDisplay,true);
        step(true);
        assert(publishPan(pin,high).sequence!=latest.sequence);
        y700_dock_activity(DockDisplay,false,latest.sequence);
        step(hold);
        y700_pan_reset(); // UCSI reset without another delivered event
        step(false);
        assert(root.releases==prior+2);
    }
    for (unsigned i=0;i<8;++i) {
        for (unsigned bit:{DockRole,DockLoan,DockDisplay}) change(bit,(i&bit)!=0);
        step(i!=0);
        assert(y700_dock_users()==i);
    }
    std::atomic<unsigned> done{0};
    auto producer=[&](unsigned bit) {
        for (unsigned i=0;i<20000;++i) change(bit,i%2==0);
        ++done;
    };
    std::thread a(producer,DockRole), b(producer,DockLoan), c(producer,DockDisplay);
    while (done!=3) { syncDockIdle(); root.flush(); }
    a.join(); b.join(); c.join();
    assert(!y700_dock_users());
    step(false);
    Manager held;
    held.host();
    held.reclaim=false;
    held.pass(Role::none);
    assert(held.gLoan.phase==LoanPhase::held && held.guard && y700_dock_users()==DockLoan);
    auto late=__atomic_load_n(&dockNotify,__ATOMIC_ACQUIRE);
    assert(late);
    root.onCreate=[] { std::thread stop(dockStop); stop.join(); };
    root.failRelease=true;
    auto releases=root.releases;
    step(true);
    assert(root.releases==releases+1);
    root.onCreate=nullptr;
    root.failRelease=false;
    step(false);
    assert(root.releases==releases+2);
    dockStop();
    dockRegister();
    runtime.wake=false;
    late();
    change(DockDisplay,true);
    assert(!runtime.wake);
    step(false);
    puts("PASS idle-only requests, host role/loan, overlap, notification loss, async replug, failures, race and stop");
}
