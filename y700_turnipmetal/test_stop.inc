// SPDX-License-Identifier: LicenseRef-MITNC-1.0
// The actual stop and disconnect decisions, with clock and teardown effects counted.
#include "Y700PhyPower.h"
namespace stoptest {
using namespace sm8750dp;
using namespace sm8750dpout;
enum class DpHotplugStatus { Active, Disconnected };
struct Bridge {
    bool fMapped=true, fOpened=true, fPixelClockOn=true, fLinkClocksOn=true, fStreamOn=true, fAuxClocksOn=true;
    bool fSinkAttached=false;
    bool fGatesOwned=true, fQmpPowered=true;
    bool fStopPending=false;
    unsigned shutdown=0, gates=0, linkWrites=0, powerCalls=0;
    uint32_t inaccessible=~0u;
    int fGcc=1, fDispCc=2, fDp=3, fTcsr=4;
    Bridge &fIo=*this;
    void live(const char *stage) { if (!std::strcmp(stage,"powerdown")) ++powerCalls; }
    bool fLinkUp=false;
    unsigned ticket=0;
    bool sameConnection() { return ticket==startEpoch; }
    unsigned duringWait=0;
    bool allowDsc() { return true; }
    bool dscHealthy() { return true; }
    bool waitBits(int, unsigned, unsigned, unsigned, int, int) {
        assert(linkWrites==1);
        if (duringWait==1) ++startEpoch;
        if (duringWait==2) connected=false;
        duringWait=0;
        return true;
    }
    void ackPendingIntr1() {}
    void ackPendingIntr2() {}
#include "SendVideo.inc"
    bool clocked() { return fMapped && fDp && fPixelClockOn && fLinkClocksOn; }
    uint32_t rd(int base, uint32_t off) {
        assert(fMapped && (base==fGcc || inaccessible!=y700dp::kGccDisplayAhb));
        if (off==inaccessible) return ~0u;
        if (off==kHwGccUsb3PhyGdsc+sm8750hw::kGdscCfgOff) return sm8750hw::kGdscPowerUpComplete;
        return off==kCcMdssGdsc || off==kHwGccUsb3PhyGdsc ? 1u<<31 : 1u;
    }
    void wr(int base, uint32_t off, uint32_t value) {
        const bool sending=base==fDp && off==kHwDpLink+kLinkStateCtrl && value==kLinkStateSendVideo;
        assert(clocked() && active()==sending);
        ++linkWrites;
    }
    bool waitIntr2Ack(unsigned,unsigned) { return true; }
    struct {
        bool fec=false, source=false, refuse=false;
        template<class Read, class Write>
        bool stop(Bridge &,Read,Write,bool attached) {
            assert(!attached && !active());
            if (refuse) return false;
            source=fec=false;
            return true;
        }
    } fDsc;
    struct {
        bool high=true;
        DpHotplugStatus status() const {return high ? DpHotplugStatus::Active : DpHotplugStatus::Disconnected;}
        void hpd(Bridge &b,bool highNow,bool irq,unsigned lanes) {
            assert(!highNow && !irq && !lanes);
            if (high) { high=false; b.stopStream(); }
        }
    } fHotplug;
#include "StopBridge.inc"
};

struct Audio {
    Bridge bridge;
    uint64_t video=4;
    unsigned accesses=0;
    uint32_t words[256]{};
#include "AudioGate.inc"
    bool current(const y700dpa::Link &l) {return accessible(l);}
    uint32_t rd(uint64_t a) { ++accesses; return words[(a-kDpLink)/4]; }
    void wr(uint64_t a,uint32_t v) { ++accesses; words[(a-kDpLink)/4]=v; }
};

void partialClocks() {
    for (auto off : {kCcDpLink,kCcDpLinkIntf,kCcDpPixel0}) {
        Audio a;
        a.words[kLinkMainlinkCtrl/4]=a.words[kLinkMainlinkReady/4]=1;
        a.words[kLinkConfigCtrl/4]=1u<<4;
        const y700dpa::Link link{{540000,2},a.video,1,true,true,true};
        y700dpa::Display<Audio> packets(a);
        assert(packets.start(link));
        const auto prior=a.accesses;
        a.bridge.inaccessible=off;
        assert(!packets.restore(link) && a.accesses==prior);
        a.bridge.inaccessible=~0u;
        assert(packets.restore(link) && a.accesses>prior);
    }
    for (unsigned off : {y700dp::kGccDisplayAhb,kHwGccUsb3PhyGdsc,
                         kHwGccUsb3PhyGdsc+sm8750hw::kGdscCfgOff,unsigned(kHwTcsrUsb3ClkRef&4095),
                         kHwGccUsb3PhyAux,kHwGccUsb3PhyComAux}) {
        Bridge b;
        b.fHotplug.high=b.fStreamOn=b.fLinkClocksOn=b.fPixelClockOn=false;
        b.inaccessible=off;
        b.unplug();
        assert(b.fStopPending && !b.gates && !b.linkWrites);
        b.inaccessible=~0u;
        b.unplug();
        assert(!b.fStopPending && b.gates==1);
    }
    Bridge gates;
    gates.fHotplug.high=gates.fStreamOn=gates.fLinkClocksOn=gates.fPixelClockOn=false;
    gates.fQmpPowered=gates.fAuxClocksOn=false;
    gates.inaccessible=y700dp::kGccDisplayAhb;
    gates.unplug();
    assert(gates.fStopPending && !gates.gates);
    gates.inaccessible=kCcDpAux;
    gates.unplug();
    assert(!gates.fStopPending && gates.gates==1);
}
}

static void testPairStop() {
    using namespace sm8750dpout;
    reg(ctl(0))=reg(ctl(1))=15;
    reg(kCtlBase+kDscActive)=3;
    dscGranted=true;
    assert(reservePair(42));
#ifdef Y700_TM03
    const auto before=writes, calls=bwCalls;
    IOLockLock(gLock);
    assert(!gPair.enable(&startEpoch,startEpoch+1) && !gPair.owned && writes==before);
    IOLockUnlock(gLock);
    rejectBw=true;
    assert(!start(qhd8::target,true));
    assert(!active() && !gPair.owned && !gPair.used && writes==before && bwCalls==calls+1 && !bwWidth);
    rejectBw=false;
    for (int fault : {1,2}) {
        const auto votes=bwCalls;
        loseOnPair=fault;
        assert(!start(qhd8::target,true));
        assert(!loseOnPair && !atWrite && writes==before && !gPair.owned && !gPair.used);
        assert(!active() && bwCalls==votes+2 && !bwWidth);
        connected=true;
    }
    for (auto event : {0,1,2,3}) {
        const auto votes=bwCalls;
        if (event==0) onSettle=[] { connected=false; };
        if (event==1) onSettle=[] { reg(kCtl1+kCtlLayerActive)=2; };
        if (event==2) onSettle=[] { reg(kCtlBase+kCtlPipeActive)=kDma0ActiveBit; };
        if (event==3) onSettle=[] { ++startEpoch; };
        assert(!start(qhd8::target,true) && !active() && !gPair.owned);
        assert(writes==before && !bwWidth && bwCalls==votes+2);
        connected=true;
        reg(kCtl1+kCtlLayerActive)=reg(kCtlBase+kCtlPipeActive)=0;
        onSettle=nullptr;
    }
    reg(ctl(0))=4;  // the pair itself is already in use
    assert(!start(qhd8::target,true) && writes==before && !gPair.owned && !bwWidth);
    reg(ctl(0))=15;
#endif
    // Partial programming, then a lost journal restore. The reservation
    // and the old bandwidth stay held through a late clear.
    failOnce=enc(0)+0x30;
    stuckActive=kDce;
    assert(!start(qhd8::target,true) && active() && gPair.owned && gPair.used);
    assert(!gStarted && !reg(kIntf0+kIntfEn));
    releasePair();
    assert(reservation==42);
#ifdef Y700_TM03
    assert(bwWidth==2560 && bwHz==240);
#endif
    stuckActive=UINT32_MAX;
    stuckFlush=true;
    heldFlush=kDscFlushBit;
    const auto beforeClear=flushWrites;
    stop();
    releasePair();
    assert(active() && reservation==42 && gPair.owned && !gPair.used && !reg(kDce));
    assert(reg(kCtlBase+kDscActive)==3 && flushWrites==beforeClear+1);
    heldFlush=0;
    stuckFlush=false;
    stop();
    assert(!active() && !gPair.owned && flushWrites==beforeClear+1);
    assert(start(qhd8::target,true));
    stoptest::Bridge b;
    b.fDsc.fec=b.fDsc.source=b.fDsc.refuse=true;
    stuckFlush=true;
    b.unplug();
    releasePair();
    assert(b.fStopPending && active() && reservation==42 && !b.linkWrites);
    stuckFlush=false;
    b.unplug();
    assert(b.fStopPending && !active() && b.linkWrites==2 && !b.gates);
    b.fDsc.refuse=false;
    b.unplug();
    assert(!b.fStopPending && b.shutdown==1 && b.gates==1 && !gPair.owned);
    releasePair();
    assert(!reservation && reg(kCtlBase+kDscActive)==3);
    dscGranted=false;
    puts("PASS DP DSC activation refusal, journal, reservation, late flush and transport rollback");
}

static void testStop(const sm8750dp::DpExternalTiming &hd,const sm8750dp::DpExternalTiming &qhd,
                     const sm8750dp::DpExternalTiming &q240,const sm8750dp::DpExternalTiming &uhd) {
    using namespace sm8750dpout;
    using namespace sm8750dp;
    using stoptest::Bridge;
    constexpr unsigned flush=kCtl1+kCtlFlush;
    testPairStop();
    stoptest::partialClocks();
    for (const auto &mode : {hd,uhd}) for (uint32_t master : {2u,~0u}) {
        const auto before=writes;
#ifdef Y700_TM03
        const auto calls=bwCalls;
#endif
        reg(kCtl1+kCtlIntfMaster)=master;
        assert(!start(mode) && !active() && writes==before && reg(kCtl1+kCtlIntfMaster)==master);
        reg(kCtl1+kCtlIntfMaster)=0;
#ifdef Y700_TM03
        assert(bwCalls==calls && !bwWidth);
        onSettle=master==2u ? +[] {reg(kCtl1+kCtlIntfMaster)=2;} : +[] {reg(kCtl1+kCtlIntfMaster)=~0u;};
        assert(!start(mode) && !active() && writes==before && reg(kCtl1+kCtlIntfMaster)==master);
        assert(bwCalls==calls+2 && !bwWidth);
        onSettle=nullptr;
        reg(kCtl1+kCtlIntfMaster)=0;
#endif
    }
    for (bool dsc : {false,true}) for (auto event : {1u,2u}) {
        Bridge after;
        after.fStreamOn=false;
        after.ticket=startEpoch;
        after.duringWait=event;
        if (dsc) {
            dscGranted=true;
            assert(reservePair(43));
            after.fDsc.fec=after.fDsc.source=true;
        }
        assert(start(dsc ? qhd8::target : hd,dsc) && active() && gPair.owned==dsc);
        assert(!after.send(dsc) && !after.duringWait && after.linkWrites==1);
        assert(!after.fStreamOn && !after.fLinkUp);
        assert(event==1 ? connected && !after.sameConnection() : !connected && after.sameConnection());
        stuckFlush=true;
        after.unplug();
        assert(active() && after.fStopPending && !after.shutdown && !after.gates && after.linkWrites==1);
        stuckFlush=false;
        after.unplug();
        assert(!active() && !after.fStopPending && after.shutdown==1 && after.gates==1);
        assert(!gPair.owned && !after.fDsc.source && after.linkWrites==(dsc ? 3u : 1u));
        releasePair();
        assert(!reservation);
        dscGranted=false;
        connected=true;
    }
    Bridge send;
    send.fStreamOn=false;
    send.ticket=startEpoch;
    assert(start(hd) && active());
    atWrite=1;
    assert(!send.send() && !atWrite && !send.linkWrites && !send.fStreamOn && !send.fLinkUp);
    send.unplug();
    assert(!active() && send.shutdown==1 && !send.fStopPending);
    Bridge ok;
    ok.fStreamOn=false;
    ok.ticket=startEpoch;
    assert(start(hd) && active());
    assert(ok.send() && ok.linkWrites==1 && ok.fStreamOn && ok.fLinkUp);
    ok.unplug();
    assert(!active() && !ok.fLinkUp && !ok.fStreamOn && ok.shutdown==1 && !ok.fStopPending);
#ifdef Y700_TM03
    loseAtEnable=true;
    assert(!start(hd) && !active() && !loseAtEnable && !atWrite && !bwWidth);
    const auto noWrite=writes, votes=bwCalls;
    onSettle=[] { ++startEpoch; };
    assert(!start(hd) && !active() && !bwWidth && writes==noWrite && bwCalls==votes+2);
    onSettle=nullptr;
#endif
    for (const auto &mode : {hd,qhd,q240,uhd}) {
        assert(start(mode));
        const auto initial=writes;
        stuckFlush=true;
        reg(flush)=1u<<dma2.flushBit;
        stop();
        assert(active() && !gStarted && writes==initial && reg(kIntf0+kIntfEn));
        assert(!start(hd) && writes==initial);
        stuckFlush=false;
        stop();
        assert(!active() && !reg(flush));
        for (uint32_t bits : {kDma0FlushBit,1u<<dma2.flushBit,1u<<6,~0u}) {
            assert(start(mode));
            Bridge b;
            const auto before=flushWrites, n=starts;
            heldFlush=bits;
            stuckFlush=true;
            const uint64_t begin=now;
            b.unplug();
            assert(b.fStopPending && !b.shutdown && !b.gates && !b.linkWrites && !b.powerCalls && active());
            assert(flushWrites==before+1 && reg(flush)==bits && now-begin==20000000);
            assert(!reg(kIntf0+kIntfStatus) && !gStarted);
            const auto reads=mmioReads;
            b.inaccessible=kCcDpLinkIntf;
            b.unplug();
            assert(b.fStopPending && active() && !b.gates && mmioReads==reads);
            b.inaccessible=~0u;
            heldFlush=0;
            for (unsigned i=0;i<6;++i) {
                b.unplug();
                assert(b.fStopPending && active() && !start(hd));
            }
            assert(!b.shutdown && !b.gates && starts==n && flushWrites==before+1);
            stuckFlush=false;
            b.unplug();
            assert(!b.fStopPending && b.shutdown==1 && b.gates==1 && !active() && !gTiming.width);
            assert(flushWrites==before+1 && !reg(flush) && !lock.held);
        }
        assert(start(mode));
        stuckStop=true;
        const auto before=flushWrites;
        stop();
        assert(active() && !gStarted && flushWrites==before);
        stuckStop=false;
        stop();
        assert(!active());
    }
    for (const unsigned delay : {19900,20000,20001}) {
        assert(start(hd));
        const auto count=flushWrites;
        latchTime=now+uint64_t(delay)*1000;
        stop();
        assert(active()==(delay>20000) && flushWrites==count+1);
        if (active()) { now=latchTime; stop(); }
        assert(!active() && flushWrites==count+1);
        latchTime=0;
    }
    // No old flush or foreign DSC bit may be overwritten during acquisition.
    for (auto off : {flush,kCtl1+kDscActive,kCtl1+kMergeActive}) {
        stuckFlush=true;
        reg(off)=1;
        const auto before=writes;
        assert(!start(hd) && !active() && reg(off)==1 && writes==before);
        reg(off)=0;
        stuckFlush=false;
    }
    for (auto off : {y700dp::kGccDisplayAhb,kCcMdssGdsc,kCcAhb,y700dp::kDisplayMdp,kCcDpAux,
                     kCcDpPixel0,kCcDpLink,kCcDpLinkIntf}) {
        assert(start(qhd));
        Bridge bridge;
        bridge.inaccessible=off;
        const auto before=writes, reads=mmioReads;
        bridge.unplug();
        assert(active() && bridge.fStopPending && !bridge.shutdown && !bridge.gates);
        assert(writes==before && mmioReads==reads);
        bridge.inaccessible=~0u;
        bridge.unplug();
        assert(!active() && !bridge.fStopPending && bridge.shutdown==1 && bridge.gates==1);
        Bridge partial;
        partial.fHotplug.high=partial.fStreamOn=false;
        partial.fPixelClockOn=off==kCcDpPixel0;
        partial.inaccessible=off;
        const auto noOutput=mmioReads;
        partial.stopStream();
        assert(partial.fStopPending && !partial.shutdown && mmioReads==noOutput);
        partial.inaccessible=~0u;
        partial.unplug();
        assert(!partial.fStopPending && partial.shutdown==1 && partial.gates==1 && mmioReads==noOutput);
    }
    // A failed start may have touched CTL1 without announcing a running stream.
    stuckFlush=true;
    assert(!start(hd) && active() && !gStarted);
    Bridge partial;
    partial.fStreamOn=partial.fHotplug.high=false;
    partial.unplug();
    assert(partial.fStopPending && !partial.gates && !partial.shutdown && active());
    stuckFlush=false;
    partial.unplug();
    assert(!partial.fStopPending && partial.gates==1 && partial.shutdown==1 && !active());
    puts("PASS CTL1 prior/pending/late stop, partial start and eight inaccessible clock inputs");
}
