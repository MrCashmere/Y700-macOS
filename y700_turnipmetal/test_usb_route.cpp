// SPDX-License-Identifier: BSD-2-Clause-Patent
#include <cassert>
#include <cstring>
#include "ppm.inc"
#include "Y700Supply.h"

extern "C" void model_set(unsigned ctl);
extern "C" void y700_port_status(unsigned id,unsigned flags) {
    assert(id==1 || id==2);
    const unsigned event[]={id,flags};
    std::fwrite(event,1,sizeof event,stdout);
}

#if REPORT
#include "DockInputs.inc"
#include "UsbRoute.h"
#include "Y700Pan.h"
enum { dockStarting, dockRunning, dockClosed, pdUp };
static unsigned dockState, pdState=pdUp;
static uint32_t generation=12;
static uint64_t clockMs;
static bool locked;
static struct {
    uint32_t epoch=3, pd=12;
    bool ready=true;
    Sm8750ChargeContract contract{};
} session;
static struct {
    uint64_t value=0;
    unsigned writes=0, removals=0;
    bool fail=false, stop=false, relink=false;
    bool setProperty(const char *key,uint64_t v,unsigned bits) {
        assert(!locked && !strcmp(key,"Y700DataRoute") && bits==64);
        ++writes;
        if (stop) dockState=dockClosed;
        if (relink) ++generation;
        if (fail) return false;
        value=v;
        return true;
    }
    void removeProperty(const char *key) {
        assert(!locked && !strcmp(key,"Y700DataRoute"));
        ++removals;
        value=0;
    }
} registry;
constexpr unsigned slots=4;
static struct {
    decltype(registry) *service=&registry;
    unsigned lock=2, count=0, epoch=3, head=3;
    struct { uint8_t bytes[12]{}; } inbox[slots]{};
    bool up=true;
} runtime;
static void IOLockLock(unsigned l) { assert(!locked && l==2); locked=true; }
static void IOLockUnlock(unsigned l) { assert(locked && l==2); locked=false; }
static int sm8750_qrtr_charger_pd(uint32_t *pd) { assert(!locked); *pd=generation; return pdState; }
static uint64_t uptimeMs() { return clockMs; }
#include "UsbPublish.inc"

static void expect(const ColdPpm &p,unsigned id,unsigned reason) {
    const auto v=y700_data_route(&p.c,p.now);
    assert((v&3)==id && ((v>>2)&15)==reason && (v&0xfc0)==0x100);
    if (id || reason==Y7UsbPower || reason==Y7UsbNone) assert((v>>12)==p.c.updated_ms);
}
#else
#define expect(p,id,reason) ((void)0)
#endif

static int record(Sm8750ChargeContract *c,uint64_t now,const uint8_t *buf,uint32_t length) {
    const int r=y700_receive(c,now,buf,length);
    const int values[]={r,int(model_mux())};
    std::fwrite(buf,1,length,stdout);
    std::fwrite(c,1,sizeof *c,stdout);
    std::fwrite(values,1,sizeof values,stdout);
#if REPORT
    const auto snapshot=*c;
    const auto before=model_mux();
    const auto v=y700_data_route(c,now);
    assert(before==model_mux() && !memcmp(&snapshot,c,sizeof *c));
    if (v&3) {
        assert((v&3)==before && before==c->connector && c->connected);
        assert(sm8750_contract_status_fresh(c,now) && !c->connector_event && !c->wanted);
        assert(c->stage==Sm8750ContractIdle && !c->quarantined && (v>>12)==c->updated_ms);
    }
#endif
    return r;
}

static void supply(const ColdPpm &p,bool pd) {
    PbmState b{};
    b.valid=pagani_bm_bit(PbmUsbVoltage)|pagani_bm_bit(PbmUsbOnline);
    b.value[PbmUsbVoltage]=9000000;
    b.value[PbmUsbOnline]=1;
    const auto in=erhaipower::y700Input(b,p.c,p.now);
    assert(in.port==1 && in.online && in.contractKnown==pd);
}

constexpr unsigned mouse=0x40390000u, pc=0x202b0004u, adapter=0x400b0000u;
static void trace(unsigned ver,unsigned owner) {
    const unsigned other=3-owner;
    model_set(1);
    ColdPpm q;
    q.version=ver; q.connectors=2; q.flags[1]=adapter;
    q.finish(); supply(q,true); expect(q,0,Y7UsbPower);
    q.flags[2]=mouse; q.plug(2); q.finish();
    supply(q,false); expect(q,2,Y7UsbPeripheral);
    q.flags[2]=0; q.plug(2); q.finish();
    supply(q,true); expect(q,0,Y7UsbPower);
    // No connector bit survives the PPM reset. A short-edge peripheral
    // attached while asleep must still be found behind the long-edge PD.
    const auto prior=q.c.seq;
    sm8750_contract_timeout(&q.c,q.now);
    sm8750_contract_link(&q.c,1);
    q.flags[2]=mouse;
    assert(!q.event && q.c.seq==prior);
    q.finish();
    assert(q.c.seq==prior+1 && q.c.connector==2 && !q.c.sink && model_mux()==2);
    supply(q,false); expect(q,2,Y7UsbPeripheral);
    q.flags[2]=0; q.plug(2); q.finish();
    supply(q,true); expect(q,0,Y7UsbPower);
    q.flags[1]=0; q.plug(1); q.finish(); expect(q,0,Y7UsbNone);
    model_set(1);
    ColdPpm p;
    p.version=ver; p.connectors=2; p.flags[owner]=pc;
    for (unsigned i=0;i<500 && model_mux()!=owner;i++) p.step();
    assert(model_mux()==owner);
    if (owner==1) {
        assert(!p.c.status_valid && !p.c.seq);
        expect(p,0,Y7UsbChecking);
    } else assert(p.c.status_valid && p.c.seq==1); // C1 already scanned
    p.finish(); expect(p,owner,Y7UsbPc);
#if REPORT
    // A mismatched receipt, not even one from another generation of the
    // same connector, can never describe today's decision.
    const auto saved=p.c;
    ++p.c.seq; expect(p,0,Y7UsbUnknown); p.c=saved;
    ++p.c.generation; expect(p,0,Y7UsbUnknown); p.c=saved;
    ++p.c.updated_ms; expect(p,0,Y7UsbUnknown); p.c=saved;
    ++p.c.status_flags; expect(p,0,Y7UsbUnknown); p.c=saved;
    p.c.status_valid=0; expect(p,0,Y7UsbUnknown); p.c=saved;
    p.c.connector_event=1; expect(p,0,Y7UsbChecking); p.c=saved;
    p.c.in_flight=SM8750_CONTRACT_READ; expect(p,0,Y7UsbChecking); p.c=saved;
    p.c.wire=2; expect(p,0,Y7UsbChecking); p.c=saved;
    p.c.linked=0; expect(p,0,Y7UsbUnknown); p.c=saved;
    p.c.quarantined=1; expect(p,0,Y7UsbUnknown); p.c=saved;
#endif
    p.flags[other]=mouse; p.nextEvent=owner; p.plug(other);
    for (unsigned i=0;i<300 && !p.acks;i++) p.step();
    assert(p.acks==1 && model_mux()==owner);
    expect(p,0,Y7UsbChecking);
    p.finish(); assert(model_mux()==other); expect(p,other,Y7UsbPreferred);
    const auto at=p.c.updated_ms;
    p.indication(); expect(p,0,Y7UsbChecking); p.finish();
    assert(at==p.c.updated_ms); expect(p,other,Y7UsbPreferred);
    p.plug(owner); p.finish();
    assert(p.c.updated_ms==at); expect(p,other,Y7UsbPreferred);
    sm8750_contract_refresh(&p.c); expect(p,0,Y7UsbChecking);
    p.finish(); expect(p,other,Y7UsbPeripheral);
    for (unsigned delta:{4999u,5000u}) {
        p.now=p.c.updated_ms+delta;
        const auto seq=p.c.seq;
        const auto generationBefore=p.c.generation;
        p.plug(owner); p.step();
        assert(!p.c.status_valid);
        expect(p,0,Y7UsbChecking);
        assert((p.c.generation==generationBefore)==(delta==4999));
        p.finish();
        assert(p.c.seq!=seq);
        expect(p,other,Y7UsbPeripheral);
    }
    p.now=p.c.updated_ms+15000; expect(p,other,Y7UsbPeripheral);
    ++p.now; expect(p,0,Y7UsbExpired);
    p.now=p.c.updated_ms-1; expect(p,0,Y7UsbExpired);
    p.now+=2; sm8750_contract_link(&p.c,1); expect(p,0,Y7UsbUnknown);

    // Failure keeps the previous selection and shares CHANGED with VERIFY.
    ColdPpm f;
    f.version=ver; f.connectors=2; f.flags[owner]=pc;
    f.finish(); expect(f,owner,Y7UsbPc);
    model_set(0x204u);
    f.flags[other]=mouse; f.plug(other);
    for (unsigned i=0;i<500 && !f.c.failures;++i) f.step();
    assert(f.c.failures==1 && f.c.last_error==SM8750_CONTRACT_CHANGED && model_mux()==owner);
    expect(f,0,Y7UsbMuxFailed);
#if REPORT
    const auto when=f.now-20;
    assert((y700_data_route(&f.c,f.now)>>12)==when);
    f.now=when+15000; expect(f,0,Y7UsbMuxFailed);
    assert((y700_data_route(&f.c,f.now)>>12)==when);
    ++f.now; expect(f,0,Y7UsbExpired);
    f.now=when-1; expect(f,0,Y7UsbExpired);
    f.now=when+20;
    ++f.c.failures; expect(f,0,Y7UsbUnknown); --f.c.failures;
    f.c.last_error=SM8750_CONTRACT_PAYLOAD; expect(f,0,Y7UsbUnknown);
    f.c.last_error=SM8750_CONTRACT_CHANGED;
#endif
    model_set(0x201u);
    f.flags[other]=pc; sm8750_contract_refresh(&f.c);
    for (unsigned i=0;i<500 && f.c.stage!=Sm8750ContractVerify;++i) f.step();
    assert(f.c.stage==Sm8750ContractVerify);
    f.flags[f.c.connector]=0;
    for (unsigned i=0;i<500 && f.c.failures==1;++i) f.step();
    assert(f.c.failures==2 && f.c.last_error==SM8750_CONTRACT_CHANGED);
    expect(f,0,Y7UsbUnknown);
    f.flags[owner]=pc; f.flags[other]=0;
    sm8750_contract_refresh(&f.c); f.finish(); expect(f,owner,Y7UsbPc);
    sm8750_contract_timeout(&f.c,f.now); expect(f,0,Y7UsbUnknown);

    // Status can be valid without an authorized USB PD contract.
    ColdPpm noPdo;
    noPdo.version=ver; noPdo.flags[1]=pc; noPdo.features=0;
    for (unsigned i=0;i<300 && !noPdo.c.status_valid;i++) noPdo.step();
    assert(noPdo.c.status_valid && !noPdo.c.valid && noPdo.c.last_error==SM8750_CONTRACT_RDO);
    expect(noPdo,1,Y7UsbPc);
}

static void publish() {
    ColdPpm p; p.flags[1]=mouse; p.finish();
#if REPORT
    constexpr uint64_t limit=UINT64_MAX>>13;
    assert((y7UsbRoute(2,Y7UsbPeripheral,limit)>>12)==limit);
    assert(y7UsbRoute(2,Y7UsbPeripheral,limit+1)==Y7UsbVersion);
    session.contract=p.c;
    clockMs=p.now;
    syncUsbRoute();
    assert(!registry.writes);
    dockState=dockRunning;
    syncUsbRoute();
    const auto value=registry.value;
    assert((value&3)==1 && (value>>12)==p.c.updated_ms);
    for (unsigned i=0;i<30;i++) syncUsbRoute();
    assert(registry.writes==1);
    y700_dock_activity(DockDisplay,true);
    syncUsbRoute(); assert(registry.writes==1 && registry.value==value);
    y700_dock_activity(DockRole,true);
    syncUsbRoute(); assert(registry.value==(value|64));
    y700_dock_activity(DockLoan,true);
    syncUsbRoute(); assert(registry.value==(value|192));
    y700_dock_activity(DockRole,false);
    syncUsbRoute(); assert(registry.value==(value|128));
    runtime.count=2;
    pbat_put32(runtime.inbox[3].bytes,PBM_OWNER);
    pbat_put32(runtime.inbox[0].bytes,PBM_OWNER);
    const auto stable=registry.writes;
    syncUsbRoute(); assert(registry.writes==stable && registry.value==(value|128));
    pbat_put32(runtime.inbox[0].bytes,USBC_PAN_OWNER);
    syncUsbRoute(); assert((registry.value&0xc3)==128);
    pbat_put32(runtime.inbox[3].bytes,SM8750_CONTRACT_OWNER);
    for (unsigned fault=0;fault<7;++fault) {
        generation=12+(fault==0);
        runtime.up=fault!=1; runtime.epoch=3+(fault==2); runtime.count=(fault==3);
        session.ready=fault!=4; pdState=fault==5 ? 0 : pdUp;
        clockMs=p.now+(fault==6 ? 15001 : 0);
        syncUsbRoute(); assert((registry.value&0xc3)==128);
        generation=12; runtime.up=session.ready=true; runtime.epoch=3; runtime.count=0;
        pdState=pdUp; clockMs=p.now;
        syncUsbRoute(); assert(registry.value==(value|128));
    }
    y700_dock_activity(DockLoan,false);
    registry.fail=true; syncUsbRoute();
    assert(!registry.value && registry.removals==1);
    registry.fail=false; syncUsbRoute(); assert(registry.value==value);
    registry.relink=true; session.ready=false; syncUsbRoute();
    assert(registry.value==Y7UsbVersion);
    registry.relink=false; session.ready=true; generation=12; syncUsbRoute();
    registry.relink=true; y700_dock_activity(DockRole,true); syncUsbRoute();
    assert(!registry.value && registry.removals==2);
    registry.relink=false; generation=12; syncUsbRoute();
    registry.stop=true; ++runtime.epoch; syncUsbRoute();
    assert(!registry.value && registry.removals==3);
    const auto n=registry.writes;
    syncUsbRoute(); assert(!registry.value && registry.writes==n);
#endif
}

int main() {
    for (unsigned ver:{0x110u,0x200u,0x210u})
        for (unsigned owner:{1u,2u}) trace(ver,owner);
    publish();
    assert(!failures);
    std::fprintf(stderr,"PASS dual USB status report=%d, %u wire checks\n",REPORT,checks);
}
