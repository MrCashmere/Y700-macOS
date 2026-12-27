// SPDX-License-Identifier: GPL-2.0-only
// The staged bridge and the same synthetic wire fixtures used in test.cpp.
#define main original_dp_tests
#include "tests/dp_d0_host.cpp"
#undef main
#include "Y700PhyPower.h"
#include "Shared.h"
#include "qhd240/dsc8/Lab.h"
#include "Model.h"
#include <cassert>

using sm8750dpbridge::DpBridge;
namespace hw = sm8750hw;
struct Rig {
    DpBridge b;
    y700dock::Permit permit{1,2,4,1};
    uint32_t epoch=3;
    bool leased=true, expireInLease=false, active=false;
    uint8_t gcc{}, ref{}, disp{}, qmp{}, dp{};
    unsigned fault=~0u, value=~0u, gates=0, writes=0, reads=0, sharedWrites=0;
    void (*afterGate)(Rig &)=nullptr, (*afterSleep)(Rig &)=nullptr;
    void (*afterIrq)(Rig &)=nullptr;

    // The segment is consumed and the sink's pointer advances before a lost reply.
    std::vector<uint8_t> edid=multiBlockEdid(), fifo;
    unsigned segment=0, offset=0, segments=0, offsets=0, bursts=0, interrupt=0;
    unsigned loseAt=0, lost=0, failure=kHwIntrTimeout;
    bool shortRead=false, cancel=false, revoke=false, loseClock=false, adjust=false;
    unsigned beforeLoss=0, readsAtLoss=0, loseAtDelay=0, capReads=0, zeroCaps=0, sinkCount=1;
    bool branch=false, mdpOff=false;
    unsigned irqs=0, irqReply=kHwIntrAuxDone;
    bool auxOff=false;
    unsigned unclocked=0;
    uint8_t align=1, lanes=0x77;
    int index=0;
    uint8_t reply[kDpEdidAuxChunk]{};

    explicit Rig(bool mixed=true);
    void transfer(unsigned control) {
        assert(fifo.size()>=4);
        const unsigned addr=(fifo[0]&15)*65536+fifo[1]*256+fifo[2], size=fifo[3]+1;
        assert(size<=sizeof reply);
        std::fill_n(reply,size,0);
        interrupt=kHwIntrAuxDone;
        if (!(control&kHwAuxTransI2c)) {
            if (addr==0) {
                ++capReads;
                reply[0]=capReads<=zeroCaps ? 0 : 0x14;
                reply[1]=0x1e; reply[2]=4; reply[5]=branch ? 5 : 0;
            } else if (addr==0x60) {
                assert(size==sizeof lab.caps);
                std::copy_n(lab.caps,size,reply);
            } else if (addr==0x90) reply[0]=lab.supportsFec;
            else if (addr==kDpSinkCount) {
                reply[0]=uint8_t(sinkCount);
                if (size==kDpHpdIrqBytes) {
                    ++irqs;
                    interrupt=irqReply;
                    reply[1]=4; // CP_IRQ, no topology change on its own
                    reply[2]=reply[3]=lanes;
                    reply[4]=align;
                }
            } else if (addr==0x202) {
                if (adjust) {
                    // Clock recovery asks for a new drive, then the training
                    // loop retires its pattern even when setPhy refuses it.
                    reply[4]=1;
                    beforeLoss=writes;
                    fault=hw::kGccUsb3PhyAux;
                } else {reply[0]=reply[1]=0x77; reply[2]=1;}
            }
        } else if (!(fifo[0]&16)) {
            assert((control&kHwAuxTransNoStop) && size==1 && fifo.size()==5);
            if (addr==0x30) {segment=fifo[4]; ++segments;}
            else {assert(addr==0x50); offset=fifo[4]; ++offsets;}
        } else {
            assert(addr==0x50 && !(control&kHwAuxTransNoStop));
            const unsigned at=segment*256+offset;
            assert(at+size<=edid.size());
            std::copy_n(edid.data()+at,size,reply);
            ++bursts;
            segment=0;
            offset=(offset+size)&255;
            shortRead=false;
            if (at==loseAt && lost) {
                --lost;
                if (cancel) ++epoch;
                if (revoke) leased=false;
                if (loseClock) {beforeLoss=writes; fault=hw::kGccUsb3PhyComAux;}
                shortRead=failure==kHwIntrAuxDone;
                interrupt=failure;
            }
        }
    }
};
static Rig *rig;
Rig::Rig(bool mixed) {
    rig=this;
    b.fGcc=&gcc; b.fTcsr=&ref; b.fDispCc=&disp; b.fQmp=&qmp; b.fDp=&dp;
    b.fMapped=b.fOpened=b.fPowered=b.fGatesOwned=b.fQmpPowered=b.fQmpComConfigured=true;
    b.fAuxClocksOn=b.fLinkClocksOn=b.fPhyConfigured=true;
    b.fPhyRateKhz=kDpRbrKhz; b.fPhyLanes=mixed ? 2 : 4;
    b.bindEpoch(&epoch,epoch);
    b.fBorrowed=mixed;
    if (mixed) b.bindShared(permit);
    b.setEnableMode(3);
}

extern "C" int y700_dp_current() {
    if (rig->expireInLease) ++rig->epoch;
    return rig->leased;
}
extern "C" uint32_t y700_dp_usb_config() { assert(false); return 0; }
static void IODelay(unsigned us) {
    if (us && us==rig->loseAtDelay) {
        rig->fault=hw::kGccUsb3PhyComAux;
        rig->beforeLoss=rig->writes;
        rig->readsAtLoss=rig->reads;
        rig->loseAtDelay=0;
    }
}
static void IOSleep(unsigned ms) {
    if (ms==20 && rig->afterSleep) rig->afterSleep(*rig);
}
static void IOLog(const char *,...) {}
namespace sm8750dpout {
bool active() { return rig->active; }
void stop() { rig->active=false; }
void resetFront() { assert(!active()); }
bool start(const DpExternalTiming &,bool,const uint32_t *epoch,uint32_t ticket) {
    assert(!active() && epoch && *epoch==ticket);
    return rig->active=true;
}
}

static uint32_t mmioRd32(volatile uint8_t *base,unsigned off) {
    auto &r=*rig;
    if (r.auxOff && (base==&r.dp || base==&r.qmp)) ++r.unclocked;
    if (base==&r.gcc || base==&r.ref) {
        if (off==r.fault) return r.value;
        if (off==hw::kGccUsb3PhyGdsc) return hw::kGdscPwrOn;
        if (off==hw::kGccUsb3PhyGdsc+hw::kGdscCfgOff) return hw::kGdscPowerUpComplete;
        return 1;
    }
    if (base==&r.disp) {
        if (off==kHwCcMdssGdsc) return hw::kGdscPwrOn;
        if (off==y700dp::kDisplayMdp && r.mdpOff) return hw::kCbcrClkOff;
        if (off==kCcDpAux && r.auxOff) return hw::kCbcrClkOff;
        return off==kCcDpLink || off==kCcDpLinkIntf || off==kCcDpAux;
    }
    if (base==&r.qmp) {
        ++r.reads;
        if (r.loseAtDelay==1000) return 0; // first PLL poll, before its existing wait
        return kCReady|kCmnFreqDone|kCmnPllLocked|kPhyTsyncDone|kPhyReady;
    }
    assert(base==&r.dp);
    if (off==kAhbIntrStatus) return r.interrupt;
    if (off==kHwDpAux+kHwAuxData) {
        int i=r.index++;
        if (r.afterIrq && r.irqs && i==int(kDpHpdIrqBytes)-1) {
            auto change=r.afterIrq;
            r.afterIrq=nullptr;
            change(r);
        }
        return i<0 ? 0 : (unsigned(i+(r.shortRead && i==7))<<16)|(unsigned(r.reply[i])<<8);
    }
    if (off==kHwDpLink+kLinkMainlinkReady) return 1u | (0xfu<<3);
    return 0;
}
static void mmioWr32(volatile uint8_t *base,unsigned off,unsigned v) {
    auto &r=*rig;
    if (r.auxOff && (base==&r.dp || base==&r.qmp)) ++r.unclocked;
    if (base==&r.qmp) {
        ++r.writes;
        if (off<kQmpDpSerdes) ++r.sharedWrites;
    } else if (base==&r.gcc || base==&r.ref) ++r.sharedWrites;
    else if (base==&r.disp && off==kCcDpLink && !(v&1)) {
        if (!r.gates++ && r.afterGate) r.afterGate(r);
    } else if (base==&r.dp) {
        if (off==kAhbIntrStatus) r.interrupt=0;
        if (off==kHwDpAux+kHwAuxData) {
            if (v==0x80000001u) {r.index=-1; return;}
            if (v>>31) r.fifo.clear();
            r.fifo.push_back(uint8_t(v>>8));
        }
        if (off==kHwDpAux+kAuxTransCtrl && (v&kHwAuxTransGo)) r.transfer(v);
    }
}

#include "Model.inc"
namespace sm8750dpbridge {
bool DpBridge::init() { return fMapped; }
void DpBridge::note(const char *,...) {}
void DpBridge::live(const char *) {}
bool DpBridge::waitIntr2Ack(uint32_t,uint32_t) {return true;}
void DpBridge::ackPendingIntr1() {}
void DpBridge::ackPendingIntr2() {}
}

static void clocks() {
    for (bool mixed : {false,true}) {
        Rig good(mixed);
        CHECK(good.b.fIo.setPhy(kDpHbrKhz,good.b.fPhyLanes,0,0));
        CHECK(good.writes>1 && good.gates==1 && good.b.fLinkClocksOn && !good.sharedWrites);
        for (unsigned off : {y700dp::kGccDisplayAhb,hw::kGccUsb3PhyGdsc,
                hw::kGccUsb3PhyGdsc+hw::kGdscCfgOff,unsigned(kHwTcsrUsb3ClkRef&4095),
                hw::kGccUsb3PhyAux,hw::kGccUsb3PhyComAux}) {
            Rig r(mixed);
            r.fault=off;
            CHECK(!r.b.fIo.setPhy(kDpHbrKhz,r.b.fPhyLanes,0,0) && !r.writes && !r.reads);
            r.b.fIo.teardown();
            r.b.powerDown();
            CHECK(r.b.stopPending() && r.b.fGatesOwned && r.b.fQmpPowered && !r.writes);
            r.fault=~0u;
            r.b.powerDown();
            CHECK(!r.b.stopPending() && !r.b.fGatesOwned && !r.b.fQmpPowered && r.writes);
            const auto done=r.writes;
            r.b.powerDown();
            CHECK(done==r.writes && (!mixed || !r.sharedWrites));
        }
    }
    for (unsigned branch : {hw::kGccUsb3PhyAux,hw::kGccUsb3PhyComAux}) {
        Rig r;
        r.fault=branch; r.value=hw::kCbcrClkOff|hw::kCbcrClkEnable;
        CHECK(!r.b.fIo.setPhy(r.b.fPhyRateKhz,2,1,0) && !r.writes);
    }
    for (int where : {0,1}) {
        for (void (*fault)(Rig &) : {+[](Rig &r){r.fault=hw::kGccUsb3PhyAux;},
                                     +[](Rig &r){r.fault=hw::kGccUsb3PhyComAux;},
                                     +[](Rig &r){++r.epoch;}, +[](Rig &r){r.leased=false;},
                                     +[](Rig &r){++r.permit.display;}}) {
            Rig r;
            (where ? r.afterSleep : r.afterGate)=fault;
            CHECK(!r.b.fIo.setPhy(kDpHbrKhz,2,0,0) && r.writes==unsigned(where) && !r.reads);
            CHECK(!r.b.fLinkClocksOn && !r.sharedWrites);
        }
    }
    for (unsigned gdsc : {0u,hw::kGdscPwrOn|hw::kGdscSwCollapse}) {
        Rig r;
        r.fault=hw::kGccUsb3PhyGdsc; r.value=gdsc;
        CHECK(!r.b.fIo.setPhy(kDpHbrKhz,2,0,0) && !r.writes && !r.reads);
    }
    for (unsigned us : {1000u,2000u}) {
        Rig r;
        r.loseAtDelay=us;
        CHECK(!r.b.fIo.setPhy(kDpHbrKhz,2,0,0) && !r.loseAtDelay);
        CHECK(r.writes==r.beforeLoss && r.reads==r.readsAtLoss && !r.sharedWrites);
    }
    Rig pattern;
    pattern.adjust=true;
    CHECK(pattern.b.fHotplug.hpd(pattern.b.fIo,true,false,2)==Hotplug::TrainFailed);
    CHECK(pattern.beforeLoss && pattern.beforeLoss==pattern.writes && pattern.b.stopPending());
    Rig aux;
    aux.loseAt=256; aux.lost=1; aux.failure=kHwIntrAuxError; aux.loseClock=true;
    CHECK(aux.b.fHotplug.hpd(aux.b.fIo,true,false,2)==Hotplug::EdidAuxError);
    CHECK(aux.beforeLoss && aux.beforeLoss==aux.writes && aux.b.stopPending());
    Rig r;
    r.expireInLease=true;
    CHECK(!r.b.fIo.setPhy(kDpHbrKhz,2,0,0) && !r.writes && !r.gates);
}

static void admission() {
    Rig dark;
    dark.mdpOff=true;
    CHECK(!dark.b.displayReady() && !dark.writes && !dark.capReads);
    dark.mdpOff=false;
    CHECK(dark.b.displayReady() && !dark.writes && !dark.capReads);
    // A zero revision already reaches the worker retry policy. Do not turn
    // the first 16-byte ACK into a new blocking loop ahead of training.
    Rig slow;
    slow.zeroCaps=1;
    const PortState port{true,true,true,true,kMuxUsb3Dp,0,4,kSvidDp};
    slow.b.reconcile(port,true,false);
    CHECK(!slow.b.linkUp() && slow.b.fHotplug.status()==Hotplug::TrainFailed && slow.b.retryable());
    CHECK(slow.capReads==1 && !slow.bursts && !slow.active);
    CHECK(slow.b.fHotplug.hpd(slow.b.fIo,false,false,0)==Hotplug::Disconnected);
    slow.b.reconcile(port,true,false);
    CHECK(slow.b.linkUp() && slow.active && slow.capReads==2);

    // Same timing as the DSC coexistence model. Only complete, validated
    // EDID may publish stereo or append the optional two-lane 240 Hz mode.
    Block cta{2,3,6,0x40,0x41,16};
    seal(cta.data());
    auto detail=displayIdTimingBlock(true);
    constexpr unsigned clock=qhd8::clockKhz-1;
    detail[8]=uint8_t(clock); detail[9]=uint8_t(clock>>8); detail[10]=uint8_t(clock>>16);
    detail[22]=49;
    sealDisplayId(detail);
    Rig r;
    r.edid=wireEdid({baseBlock(k1080p60,2),cta,detail});
    r.b.grantDsc(true);
    r.loseAt=256; r.lost=1;
    r.b.reconcile(port,true,false);
    const auto &modes=r.b.fHotplug.modes();
    CHECK(r.b.linkUp() && modes.count==2 && modes.modes[1]==qhd8::target && !r.b.compressed());
    size_t n=0;
    auto *edid=r.b.audioEdid(n);
    CHECK(n==r.edid.size() && y700dpa::acceptsStereo(edid,n));
    CHECK(r.b.fHotplug.hpd(r.b.fIo,false,false,0)==Hotplug::Disconnected);
    CHECK(!r.b.audioEdid(n) && !n);
    detail[8]^=1;
    seal(detail.data()); // a valid block checksum cannot hide the bad inner checksum
    r.edid=wireEdid({baseBlock(k1080p60,2),cta,detail});
    r.b.reconcile(port,true,false);
    CHECK(r.b.fHotplug.status()==Hotplug::BadEdid && r.b.fHotplug.probe().attempts==0);
    CHECK(!r.b.audioEdid(n) && !n && !modes.count && !r.active);
}

static void edid() {
    Rig good;
    CHECK(good.b.fHotplug.hpd(good.b.fIo,true,false,2)==Hotplug::Active && good.active);
    CHECK(good.bursts==32 && good.offsets==32 && good.segments==16);
    CHECK(good.b.fHotplug.hpd(good.b.fIo,false,false,0)==Hotplug::Disconnected && !good.active);
    size_t bytes=1;
    CHECK(!good.b.audioEdid(bytes) && !bytes);
    for (unsigned i : {0u,127u,255u,383u,511u}) {
        Rig r;
        r.edid[i]^=1;
        CHECK(r.b.fHotplug.hpd(r.b.fIo,true,false,2)==Hotplug::BadEdid);
        CHECK(!r.b.audioEdid(bytes) && !bytes && !r.active);
    }
    for (auto cta : {Block{2,3,6,0,0x41,128},Block{2,3,5,0,0x5f},Block{2,3,6,0,0x41,16}}) {
        Rig r;
        if (cta[5]==16) cta[126]=1;
        seal(cta.data());
        r.edid=wireEdid({baseBlock(k1080p60,1),cta});
        CHECK(r.b.fHotplug.hpd(r.b.fIo,true,false,2)==Hotplug::BadEdid);
        CHECK(!r.b.fHotplug.probe().attempts && !r.b.audioEdid(bytes) && !bytes);
    }
    for (unsigned count : {0u,1u,2u}) {
        Rig r;
        r.branch=true; r.sinkCount=count;
        CHECK(r.b.fHotplug.hpd(r.b.fIo,true,false,2)==(count==0 ? Hotplug::NoSink :
            count==1 ? Hotplug::Active : Hotplug::UnsupportedTopology));
        CHECK(r.bursts==(count==1 ? 32u : 0u));
    }
    Rig excess;
    excess.edid[126]=255;
    seal(excess.edid.data());
    CHECK(excess.b.fHotplug.hpd(excess.b.fIo,true,false,2)==Hotplug::BadEdid && excess.bursts==8);
    for (unsigned at : {32u,256u,496u}) {
        for (unsigned fault : {kHwIntrTimeout,kHwIntrWrongCnt,kHwIntrAuxError,kHwIntrAuxDone,kHwIntrI2cDefer,
                               kHwIntrWrongCnt|kHwIntrAuxDone}) {
            Rig r;
            r.loseAt=at; r.lost=1; r.failure=fault;
            CHECK(r.b.fHotplug.hpd(r.b.fIo,true,false,2)==Hotplug::Active);
            size_t n=0;
            auto p=r.b.audioEdid(n);
            CHECK(p && n==r.edid.size() && std::equal(r.edid.begin(),r.edid.end(),p));
            CHECK(!r.lost && r.bursts==33 && r.offsets==33 && r.segments==16+(at>=256));
        }
    }
    for (bool detach : {false,true}) {
        Rig cancelled;
        cancelled.loseAt=256; cancelled.lost=1; cancelled.cancel=detach; cancelled.revoke=!detach;
        CHECK(cancelled.b.fHotplug.hpd(cancelled.b.fIo,true,false,2)==Hotplug::EdidAuxError);
        CHECK(cancelled.bursts==17 && cancelled.segments==1 && !cancelled.active);
    }
    for (unsigned fault : {kHwIntrTimeout,kHwIntrI2cNack,kHwIntrWrongCnt,kHwIntrAuxDone,
                           kHwIntrWrongAddr,kHwIntrPllUnlock,kHwIntrWrongCnt|kHwIntrPllUnlock}) {
        Rig r;
        r.loseAt=256; r.lost=32; r.failure=fault;
        CHECK(r.b.fHotplug.hpd(r.b.fIo,true,false,2)==Hotplug::EdidAuxError);
        const bool retry=fault==kHwIntrTimeout || fault==kHwIntrWrongCnt || fault==kHwIntrAuxDone;
        const unsigned attempts=retry ? kDpEdidAuxAttempts : 1;
        CHECK(r.bursts==16+attempts && r.segments==attempts && r.offsets==r.bursts);
        size_t n=1;
        CHECK(!r.b.audioEdid(n) && !n && !r.active);
    }
}

// Compare the IRQ cases in 1732f323 against the existing Y700 policy.
// Exercise the FC worker's actual IRQ predicate, including the DSC check.
// The raw cached EDID also describes audio and modes absent from the menu.
static void irq() {
    const PortState port{true,true,true,true,kMuxUsb3Dp,0,4,kSvidDp};
    for (bool branch : {false,true}) {
        Rig r;
        r.branch=branch;
        r.b.reconcile(port,true,false);
        CHECK(r.active && r.b.linkUp());
        const auto starts=r.b.activations(), reads=r.bursts;
        for (unsigned i=0;i<32;++i) CHECK(r.b.healthyIrq());
        CHECK(r.irqs==32 && r.bursts==reads && r.b.activations()==starts);
        r.lanes=0x17;
        CHECK(!r.b.healthyIrq());
        r.lanes=0x77;
        r.align=0x41;
        r.sinkCount=0;
        CHECK(r.b.healthyIrq()==!branch);
        r.sinkCount=2;
        CHECK(r.b.healthyIrq()==!branch && r.bursts==reads);
        r.sinkCount=1;
        CHECK(r.b.healthyIrq()==!branch);
        CHECK(r.bursts==reads && r.b.activations()==starts);
        r.b.fDsc.fec=true;
        r.align=1;
        CHECK(!r.b.healthyIrq());
        r.b.fDsc.fec=false;
        CHECK(r.b.healthyIrq() && r.active);
        const auto done=r.bursts, irqs=r.irqs;
        r.irqReply=kHwIntrTimeout;
        CHECK(!r.b.healthyIrq() && r.irqs==irqs+8); // existing native AUX budget
        r.irqReply=kHwIntrPllUnlock;
        CHECK(!r.b.healthyIrq() && r.irqs==irqs+9 && r.bursts==done);
        CHECK(r.active && r.b.activations()==starts);
    }
    // A branch change must return to the worker after one status read.
    // The last status byte can already be stale. No E-DDC scan can prove
    // the stream is still safe, even when it would return identical bytes.
    for (void (*change)(Rig &) : {+[](Rig &s){s.edid[12]^=1; seal(s.edid.data());},
                                  +[](Rig &s){s.edid.back()^=1;},
                                  +[](Rig &s){s.loseAt=496; s.lost=1; s.failure=kHwIntrTimeout;},
                                  +[](Rig &s){s.loseAt=496; s.lost=1; s.failure=kHwIntrAuxDone;},
                                  +[](Rig &s){s.sinkCount=0;}, +[](Rig &s){s.lanes=0x17;},
                                  +[](Rig &s){++s.epoch;}, +[](Rig &s){s.leased=false;},
                                  +[](Rig &s){s.auxOff=true;}}) {
        Rig r;
        r.branch=true;
        r.b.reconcile(port,true,false);
        CHECK(r.active && r.b.linkUp());
        const auto original=r.edid;
        const auto transfers=r.b.fAuxTransfers, bursts=r.bursts;
        r.align=0x41;
        r.afterIrq=change;
        CHECK(!r.b.healthyIrq());
        CHECK(!r.afterIrq && !r.unclocked && r.irqs==1);
        CHECK(r.b.fAuxTransfers==transfers+1 && r.bursts==bursts);
        size_t n=0;
        auto *saved=r.b.audioEdid(n);
        CHECK(saved && n==original.size() && std::equal(original.begin(),original.end(),saved));
        CHECK(r.b.activations()==1 && r.active); // stop belongs to the worker
        if (r.auxOff) {
            r.b.reconcile({},false,false);
            CHECK(r.b.stopPending() && r.active && r.b.fGatesOwned && !r.unclocked);
            CHECK(r.b.fAuxTransfers==transfers+1);
            r.auxOff=false;
            r.b.reconcile({},false,false);
            CHECK(!r.b.stopPending() && !r.active && !r.b.fGatesOwned && !r.unclocked);
        }
    }
}

int main() {
    clocks();
    std::printf("DP retraining failures: %d\n",failures);
    int before=failures;
    edid();
    admission();
    std::printf("DP EDID/AUX failures: %d\n",failures-before);
    before=failures;
    irq();
    std::printf("DP IRQ failures: %d\n",failures-before);
    return failures!=0;
}
