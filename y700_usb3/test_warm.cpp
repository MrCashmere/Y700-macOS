// SPDX-License-Identifier: BSD-2-Clause-Patent
#define main upstream_xhci_main
#include "tests/xhcihost_host.cpp"
#undef main
#include "Y700Link.h"
#include <cassert>
using namespace y700;
struct Board : TestHal {
    bool held=false, available=true, power=true, ready=true, gate=true, refuseReturn=false;
    unsigned written=0, reads=0, revokeAfter=999, mux=0;
    uint32_t q[0x3000/4]={};
    explicit Board(Model &model):TestHal{model} {
        m.qsGeneral=0x0d; m.dctl=0; m.dsts=kDstsDevCtrlHlt;
        q[0]=0x01010101; q[kDpComTypec/4]=0x80;
        q[(kPcs+kPcsSwReset)/4]=0x01010101;
        q[(kPcs+kPcsStatus1)/4]=0x48484848;
    }
    bool current(const Session &s) {return written<revokeAfter && s.generation==1;}
    bool tryPin(const Session &) {assert(!held); return held=available;}
    bool pinned() {return held;}
    bool unpin() {
        assert(held && m.qsGeneral==0x0d);
        if (refuseReturn) return false;
        held=false;
        return true;
    }
    uint32_t rd(uint64_t pa) {
        if (pa==kGcc+kGccUsb3PhyGdsc) return power ? 0xfa222800 : 0;
        if (pa==kGcc+kGccUsb3PhyAux || pa==kGcc+kGccUsb3PhyComAux ||
            pa==kGcc+kGccUsb30MockUtmi || pa==kTcsrUsb3ClkRef) return 1;
        if (pa==kGcc+pipeParent) return mux;
        if (pa==kGcc+kGccUsb3PhyPipe)
            return gate && q[(kPcs+kPcsStart)/4]==3 ? 0x08000001 : 0x88000001;
        if (pa>=kQmp && pa<kQmp+kQmpBytes) {
            assert(power && held && pa<kQmp+0x3000);
            ++reads;
            if(pa==kQmp+kPcs+kPcsStatus1 && ready && q[(kPcs+kPcsStart)/4]==3) return 0;
            return q[(pa-kQmp)/4];
        }
        return TestHal::rd(pa);
    }
    void wr(uint64_t pa, uint32_t v) {
        if(pa>=kQmp && pa<kQmp+kQmpBytes) {
            assert(power && held && pa<kQmp+0x3000 && prtcap(m.gctl)==kPrtcapDevice);
            ++written; q[(pa-kQmp)/4]=v;
        } else {
            assert(pa<kGcc || pa>=kGcc+0x100000);
            TestHal::wr(pa,v);
        }
    }
};
#include "test_route_fixture.h"
#include "test_link.inc"
int main() {
    testLink();
    for(unsigned mode=0;mode<15;++mode){
        Model m;
        Board b(m);
        HostSession<Board> session(b);
        unsigned cc=mode==1?2:1;
        auto r=route(cc);
        if(mode==2)b.power=false;
        if(mode==3)b.available=false;
        if(mode==4)b.mux=2;
        if(mode==5)b.gate=false;
        if(mode==6)b.ready=false;
        if(mode==7)b.q[0]=3;
        if(mode==8)b.revokeAfter=70;
        if(mode==9)cc=2;
        if(mode==10)b.refuseReturn=true;
        if(mode==11)r.invalidate();
        if(mode==12)b.q[kDpComTypec/4]|=kTypecInvertCc;
        if(mode==13)m.gsnpsid=0;
        if(mode==14)m.pipeClock=false;
        bool up=session.enter(r,15,1,0,cc,true,HostPolicy{});
        if (mode==14) {
            assert(!up && !session.safe && b.held && !session.leave());
            m.pipeClock=true;
            m.csftrstReads=1;
            assert(session.leave());
        }
        if(mode==8 || mode==13 || mode==14) {
            assert(!up && !session.live && session.safe && !b.held && m.qsGeneral==13);
            assert(prtcap(m.gctl)==kPrtcapDevice);
            if (mode==13)assert(!b.reads && !b.written);
            if (mode==8)assert(m.stores.empty());
            continue;
        }
        assert(up);
        bool ss=mode<2 || mode==10;
        assert(session.lease.active==ss && m.qsGeneral==(ss?4u:13u));
        if(ss)assert(b.q[kDpComTypec/4]==0x80+cc+1);
        if(mode==2 || mode==3 || mode==4 || mode==9 || mode==11)assert(!b.reads);
        if(mode==7)assert(!b.written);
        if(mode==10) {
            assert(!session.leave() && !session.safe && b.held);
            b.refuseReturn=false;
        }
        assert(session.leave() && session.safe && !b.held && m.qsGeneral==13);
        assert(b.q[kDpComTypec/4]==(mode==12?0x84u:0x80u) && !b.q[(kPcs+kPcsStart)/4]);
    }
    // Ten complete cable cycles on one controller. Alternate USB3 and
    // default USB2, rotate the cable and ensure that no pin remains held.
    {
        Model m;
        Board b(m);
        HostSession<Board> h(b);
        for(unsigned i=0;i<10;++i){
            unsigned cc=1+((i/2)%2);
            auto r=route(cc);
            if(i%2)r.invalidate();
            assert(h.enter(r,15,1,0,cc,true,HostPolicy{}));
            assert(h.lease.active==(i%2==0));
            assert(h.leave() && h.safe && !b.held && !h.lease.active);
            assert(m.qsGeneral==13 && b.q[kDpComTypec/4]==0x80);
        }
    }
    std::puts("10 alternating warm USB3 / original USB2 cable cycles passed");
    std::puts("Y700 warm PHY -> upstream hostSwitch -> backToDevice: 15 model paths passed");
}
