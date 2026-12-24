// SPDX-License-Identifier: BSD-2-Clause-Patent
#include "test_usb_hardware.h"

struct Fixture {
    Model m;
    Hardware b{m};
    const std::map<uint64_t,uint32_t> initial=b.clock;
    Gen2<Hardware> usb{b};
    Route r=route(1,5000);
    Progress start(unsigned cc=1) { return usb.start(r,15,1,0,cc,true,HostPolicy{}); }
    Progress poll(unsigned t) { return usb.poll(r,t,1,1); }
    void restored() {
        assert(!b.held && m.qsGeneral==13 && prtcap(m.gctl)==kPrtcapDevice);
        assert(b.clock==initial && m.violations.empty());
        assert(b.q[kDpComTypec/4]==0x80 && b.q[kDpComSwReset/4]==1);
        assert(!b.q[kDpComResetOvrd/4] && !b.q[(kPcs+kPcsStart)/4]);
        assert(b.q[(kPcs+kPcsSwReset)/4]==1);
    }
};

// Exercise the same interface compiled for arm64e.
void ownership() {
    Model m;
    Hardware b(m);
    Standalone<Hardware> usb(b);
    Grant ticket;
    const Resources ready{true,true,true,true,true,true,true};
    ControllerLoan loan;
    auto r=route(1);
    auto offer=[&](const Resources &v) {return ticket.offer(loan,v,r,16,1,0,1);};
    auto start=[&](const Resources &v) {return usb.start(loan,v,r,17,1,0,1,HostPolicy{});};
    assert(!offer(ready) && loan.begin(13,0,false));
    const auto original=r;
    r.witnesses.pan.svid=sm8750ucsi::kSvidDp;
    r.witnesses.pan.mux=sm8750ucsi::kMuxUsb3Dp;
    r.witnesses.pan.dp=4|64;
    assert(!offer(ready) && ticket.free() && start(ready)==Progress::idle && !b.writes);
    r=original;
    for (auto missing : {&Resources::controllerReleased,&Resources::l2d,&Resources::l3g,
                         &Resources::domain,&Resources::dpIdle,&Resources::routeLocked,
                         &Resources::awakeHeld}) {
        Resources v=ready;
        v.*missing=false;
        assert(!offer(v) && ticket.free() && start(v)==Progress::idle && !b.writes);
    }
    assert(offer(ready) && !offer(ready));
    assert(ticket.withdraw() && ticket.free());
    assert(offer(ready));
    Session s{};
    assert(r.session(s,16,1,true,true,1));
    auto stale=s; ++stale.generation;
    assert(!ticket.tryPin(stale));
    auto wrong=s; wrong.dsp=1;
    assert(!ticket.tryPin(wrong));
    assert(ticket.tryPin(s) && ticket.current(s) && !ticket.tryPin(s));
    assert(!ticket.withdraw() && !ticket.current(s) && ticket.pinned());
    assert(ticket.unpin() && ticket.free());
    b.held=true; // physical resources held by the caller until finish succeeds
    m.dsts=~0u;
    assert(start(ready)==Progress::idle && !b.writes && usb.withdraw());
    m.dsts=kDstsDevCtrlHlt;
    assert(start(ready)==Progress::training);
    loan.started();
    b.run();
    assert(!usb.withdraw());
    assert(usb.poll(r,31,1,1)==Progress::drain);
    assert(!usb.finish(true) && !usb.withdraw());
    b.halt();
    m.usbsts|=kUsbStsHse;
    assert(!usb.finish(true) && !usb.withdraw());
    b.halt();
    assert(usb.finish(true) && usb.withdraw());
    b.held=false;
    assert(b.clock[Hardware::pipe]==Hardware::gated && m.violations.empty());
}

int main() {
    ownership();
    for(unsigned i=0;i<8;++i) {
        Fixture f;
        if (i==0) f.b.clock[Hardware::parent]=1;
        if (i==1) f.b.clock[Hardware::pipe]|=1; // XO, already enabled
        if (i==2) f.b.q[kDpComSwReset/4]=0;
        if (i==3) f.b.q[(kPcs+kPcsStatus1)/4]=0;
        if (i==4) f.b.q[(kPcs+kPcsStatus1)/4]=0xff;
        if (i==5) f.m.gctl|=kGctlCoreSoftReset;
        if (i==6) f.b.domain=~0u;
        if (i==7) f.m.dctl|=kDctlRunStop;
        auto original=f.b.clock;
        assert(f.start()==Progress::idle && !f.b.held && !f.b.touches && !f.b.portsRead);
        assert(f.m.stores.empty() && original==f.b.clock);
    }
    {
        Fixture f;
        f.m.pipeClock=false;
        assert(f.start()==Progress::blocked && f.b.held);
        auto written=f.b.writes;
        assert(!f.usb.finish(true) && f.b.writes==written);
        f.m.pipeClock=true;
        f.m.csftrstReads=1;
        assert(f.usb.finish(true)); f.restored();
    }
    for (auto cc : {1u,2u}) for (auto rate : {4u,5u}) {
        Fixture f;
        f.r=route(cc,5000);
        f.b.delayPipe=8;
        assert(f.start(cc)==Progress::training && f.m.qsGeneral==4);
        assert(f.b.q[kDpComTypec/4]==0x80+cc+1);
        f.b.run();
        auto sample=[&](unsigned t){return f.usb.poll(f.r,t,1,cc);};
        assert(sample(20)==Progress::training);
        f.b.port=kPortCcs|kPortPed|kPortPp|(rate<<10);
        assert(sample(25)==Progress::training && sample(41)==Progress::training);
        assert(sample(45)==(rate==5 ? Progress::gen2 : Progress::gen1));
        const auto writes=f.b.writes;
        assert(!f.usb.finish(false) && !f.usb.finish(true) && f.b.writes==writes);
        f.b.halt();
        assert(f.usb.finish(true));
        f.restored();
    }
    for (unsigned i=0;i<10;++i) {
        Fixture f;
        auto &r=f.r;
        if (i<=4) {
            auto e=r.witnesses.pan;
            if (i==0) e.mux=sm8750ucsi::kMuxDp4;
            if (i==1) e.mux=sm8750ucsi::kMuxUsb3Dp;
            if (i==2) e.dp=1;
            if (i==3) e.svid=0xff01;
            if (i==4) e.full=false;
            auto epoch=r.epoch;
            assert(!r.event(e,epoch,0,14));
            assert(!r.event(r.witnesses.pan,epoch,0,15));
        }
        assert(f.usb.start(r,15,i==5?2:1,i==6?1:0,i==7?2:i==8?0:1,i!=9,HostPolicy{})==Progress::idle);
        assert(!f.b.votes && !f.b.writes && !f.b.portsRead);
    }
    for (unsigned i=0;i<12;++i) {
        Fixture f;
        if (i==0) f.b.grant=false;
        if (i==1) f.b.domain=0;
        if (i==2) f.b.stuckAux=true;
        if (i==3) f.b.lock=false;
        if (i==4) f.b.q[kDpComPhyMode/4]=3;
        if (i==5) f.b.q[kDpComPhyMode/4]=2;
        if (i==6) f.b.q[kDpComSwi/4]=1;
        if (i>=7) f.b.dropAt=i-6;
        assert(f.start()==Progress::idle);
        if (i!=3) assert(!f.b.touches);
        assert(f.m.stores.empty());
        f.restored();
    }
    // Unplug after each clock/QMP setup store (before selectClock).
    for (unsigned at=1;at<=181;++at) {
        Fixture f;
        f.b.revokeAt=at;
        assert(f.start()==Progress::idle);
        assert(f.m.stores.empty());
        f.restored();
    }
    // Revoke after each QSCRATCH and DWC3 write. No client may start
    // xHCI on a revoked route, including after a partially completed switch.
    Fixture baseline;
    assert(baseline.start()==Progress::training);
    const unsigned setup=baseline.b.writes;
    assert(setup>184 && baseline.usb.finish(true));
    for(unsigned at=182;at<=setup;++at) {
        Fixture f;
        f.b.revokeAt=at;
        auto rc=f.start();
        if (at<=184) {
            assert(rc==Progress::idle);
            for(const auto &store:f.m.stores)
                assert(store.first==kQscratch+kQsGeneralCfg);
        } else {
            assert(rc==Progress::drain && f.usb.finish(true));
        }
        f.restored();
    }
    {
        Fixture f;
        assert(f.start()==Progress::training);
        f.b.run();
        f.b.port=kPortCcs|kPortPed|kPortPp|(5<<10);
        assert(f.poll(20)==Progress::training && f.poll(40)==Progress::gen2);
        f.b.port|=3<<5; // A valid U3 link can remain idle for many polls.
        for(unsigned t=100;t<=4300;t+=300) assert(f.poll(t)==Progress::gen2);
        f.b.port|=kPortCsc;
        assert(f.poll(4310)==Progress::training);
        const auto cap=f.m.cap[4];
        f.m.cap[4]+=1u<<16;
        assert(f.poll(4320)==Progress::drain);
        f.b.halt(); assert(!f.usb.finish(true));
        f.m.cap[4]=cap;
        assert(f.usb.finish(true)); f.restored();
    }
    {
        Fixture f;
        f.b.clock[Hardware::ref]=0x81;
        f.b.clock[Hardware::aux]=0x08000001;
        f.b.clock[Hardware::parent]=0x40;
        f.b.clock[Hardware::pipe]=0x88000001;
        const auto original=f.b.clock;
        assert(f.start()==Progress::training);
        f.b.run();
        assert(f.usb.poll(f.r,40,2,1)==Progress::drain);
        f.b.halt();
        assert(f.usb.finish(true) && f.b.clock==original);
    }
    {
        Fixture f;
        assert(f.start()==Progress::training);
        f.b.halt();
        assert(f.usb.finish(true));
        const auto stores=f.b.writes;
        for(unsigned i=0;i<5;++i) {
            Fixture x;
            assert(x.start()==Progress::training);
            x.b.dropAt=stores-i;
            assert(!x.usb.finish(true) && x.b.held);
            assert(x.usb.finish(true)); x.restored();
        }
    }
    {
        Fixture f;
        assert(f.start()==Progress::training);
        f.b.run();
        assert(f.poll(60)==Progress::training && f.poll(2060)==Progress::drain);
        assert(!f.usb.finish(true));
        f.b.halt(); f.b.refuseReturn=true;
        assert(!f.usb.finish(true) && f.b.held);
        f.b.refuseReturn=false;
        assert(f.usb.finish(true)); f.restored();
    }
    {
        Fixture f;
        assert(f.start()==Progress::training);
        f.b.run();
        const auto reads=f.b.portsRead;
        f.b.frozen=true;
        auto dp=f.r.witnesses.pan;
        dp.mux=sm8750ucsi::kMuxDp4;
        assert(!f.r.event(dp,f.r.epoch,0,20));
        assert(f.poll(21)==Progress::drain && f.b.portsRead==reads);
        f.b.revoked=true;
        f.b.halt(); assert(!f.usb.finish(true));
        f.b.revoked=f.b.frozen=false;
        assert(f.usb.finish(true)); f.restored();
    }
    assert(!failures);
    printf("Standalone: G gated clocks, both CC, Gen1/Gen2, no DP/dual takeover, %u cancellation points and stop/retry passed\n",setup);
}
