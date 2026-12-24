// SPDX-License-Identifier: BSD-2-Clause-Patent
#pragma once
#define main upstream_xhci_main
#include "tests/xhcihost_host.cpp"
#undef main
#include "Y700Gen2.h"
#include "Y700Grant.h"
#include <cassert>
using namespace y700;
#include "test_route_fixture.h"

// G boot survey for ref/branches/domain. R3.3 protocol revision, port
// ranges and disconnected PORTSC. PSI words and negotiated rates are synthetic.
struct Hardware : TestHal {
    static constexpr uint64_t ref=kTcsrUsb3ClkRef, aux=kGcc+kGccUsb3PhyAux,
        com=kGcc+kGccUsb3PhyComAux, parent=kGcc+pipeParent, pipe=kGcc+kGccUsb3PhyPipe;
    static constexpr uint32_t gated=0x88000000;
    std::map<uint64_t,uint32_t> clock={{ref,0},{aux,gated},{com,gated},{parent,2},{pipe,gated}};
    uint32_t q[0x3000/4]{};
    uint32_t domain=0xfa222800, port=0x0e2802a0;
    unsigned writes=0, touches=0, votes=0, revokeAt=~0u, dropAt=0, delayPipe=0, portsRead=0;
    bool held=false, grant=true, live=true, lock=true, stuckAux=false, frozen=false;
    bool refuseReturn=false, revoked=false;
    explicit Hardware(Model &model):TestHal{model} {
        m.qsGeneral=0xd; m.dctl=0; m.dsts=kDstsDevCtrlHlt;
        m.gsnpsid=0x33313130;
        m.cap[0]=0x01200030; m.cap[5]=0x2000; m.cap[6]=0x1000;
        m.usbsts=kUsbStsHalted;
        q[kDpComPhyMode/4]=1;
        q[kDpComSwReset/4]=1;
        q[(kPcs+kPcsSwReset)/4]=1;
        q[(kPcs+kPcsStatus1)/4]=0x48;
        q[kDpComTypec/4]=0x80;
    }
    bool current(const Session &s) {
        return held && live && s.connector==1 && s.generation==1 && writes<revokeAt;
    }
    bool tryPin(const Session &) { ++votes; assert(!held); return held=grant; }
    bool pinned() { return held && !revoked; }
    bool unpin() {
        assert(held && m.qsGeneral==0xd && prtcap(m.gctl)==kPrtcapDevice);
        if (refuseReturn) return false;
        held=false;
        return true;
    }
    bool started() const {
        return q[(kPcs+kPcsStart)/4]==3 && !q[(kPcs+kPcsSwReset)/4];
    }
    uint32_t rd(uint64_t pa) {
        if (pa==kGcc+kGccUsb3PhyGdsc) return domain;
        if (pa==kGcc+kGccUsb30MockUtmi) return 1;
        if (clock.count(pa)) {
            assert(held);
            auto v=clock[pa];
            if (pa==pipe && (v&1) && started() && lock) {
                if (delayPipe) --delayPipe;
                else return v&~kCbcrClkOff;
            }
            return v;
        }
        if (pa>=kQmp && pa<kQmp+kQmpBytes) {
            assert(held && pa<kQmp+0x3000 && (clock[ref]&1) && branchOn(clock[aux]) && branchOn(clock[com]));
            if (pa==kQmp+kPcs+kPcsStatus1 && started() && lock) return 0;
            return q[(pa-kQmp)/4]*0x01010101u;
        }
        if (pa>=kXhci && pa<kXhci+kXhciBytes) {
            ++portsRead;
            assert(held && prtcap(m.gctl)==kPrtcapHost);
            if (pa==kXhci+0x440) return port;
            const uint32_t caps[]={0x02000402,0x20425355,0x00180101,0,
                                   0x03100002,0x20425355,0x20000102,0,0x00050134,0x000a4135};
            if (pa>=kXhci+0x880 && pa<kXhci+0x880+sizeof(caps)) return caps[(pa-kXhci-0x880)/4];
        }
        return TestHal::rd(pa);
    }
    void wr(uint64_t pa,uint32_t v) {
        assert(pinned() && !frozen);
        ++writes;
        if (clock.count(pa)) {
            assert(m.qsGeneral==0xd && prtcap(m.gctl)==kPrtcapDevice);
            if (writes==dropAt) return;
            if (pa==parent) assert((clock[pipe]&(kCbcrClkOff|1))==kCbcrClkOff);
            if ((pa==aux || pa==com) && (v&1) && !stuckAux) v&=~kCbcrClkOff;
            if ((pa==aux || pa==com) && !(v&1)) v|=kCbcrClkOff;
            clock[pa]=v;
        } else if (pa>=kQmp && pa<kQmp+kQmpBytes) {
            unsigned off=unsigned(pa-kQmp);
            assert(v<=255 && prtcap(m.gctl)==kPrtcapDevice);
            // No DP transmitter, PLL or DP PCS address may be written.
            assert(off==0 || off==4 || off==8 || off==12 || off==16 || off==28 ||
                   (off>=0x1000 && off<0x2200));
            ++touches;
            q[off/4]=v;
        } else {
            assert(!(pa>=kXhci && pa<kXhci+kXhciBytes));
            assert(!(pa>=kGcc && pa<kGcc+0x100000));
            TestHal::wr(pa,v);
        }
    }
    void run() { m.usbcmd=kUsbCmdRun; m.usbsts=0; }
    void halt() { m.usbcmd=0; m.usbsts=kUsbStsHalted; }
};
