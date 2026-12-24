// SPDX-License-Identifier: BSD-2-Clause-Patent
#include "Y700UsbSession.h"
#include <cassert>
#include <cstdio>
#include <initializer_list>
using namespace y700;
struct Rig {
    uint32_t regs[0x2200/4]={}, cfg=0xd;
    bool resources=false, allowed=true, ready=true, canRelease=true;
    unsigned operations=0, failAt=999, claims=0, count=0;
    bool acquire(const Session &) {
        ++claims;
        resources=true;
        regs[0x1e00/4]=1;
        return allowed;
    }
    bool valid(const Session &) const { return resources && operations!=failAt; }
    bool exclusiveClockAccess() const { return true; }
    bool usbOnlyResetHeld(const Session &) const { return resources && (regs[0x1e00/4]&1); }
    bool canStop() const { return resources && cfg==0xd; }
    bool restoreResources() {
        assert(cfg==0xd && !regs[0x1e44/4] && !regs[0x1e40/4]);
        if (!canRelease) return false;
        resources=false;
        return true;
    }
    bool pipeRunning() { return ready && resources && regs[0x1e44/4]==3 && !(regs[0x1e00/4]&1); }
    bool utmiRunning() { return true; }
    uint32_t general() { return cfg; }
    void delayUs(unsigned) {}
    bool setGeneral(uint32_t v) {
        assert(resources && (v&4));
        if (!(v&(disable|selectMask))) assert(pipeRunning());
        cfg=v;
        return true;
    }
    bool update32(uint32_t off,uint32_t mask,uint32_t value) {
        assert(resources && !(off&3) && off<0x2200 && !(value&~mask));
        regs[off/4]=(regs[off/4]&~mask)|value;
        ++operations;
        return true;
    }
    bool write32(uint32_t off,uint32_t val) {
        assert(resources && count<166 && tuning[count].offset==off);
        assert(regs[0]==1 && regs[0x1c/4]==3 && regs[0x1e40/4]==1);
        regs[off/4]=val;
        ++operations; ++count;
        return true;
    }
    bool read32(uint32_t off,uint32_t &value) {
        assert(resources && off==0x1e14);
        value=ready?0:64;
        ++operations;
        return true;
    }
};
int main(){
    PortView v{};
    v.known=v.connected=v.orientationKnown=v.agree=true;
    v.orientation=1; v.vbus=1; v.role.role=Role::host;
    Session s{1,1,1,1,5,true,true,true,v};
    sm8750ucsi::PortNotification n{};
    n.ok=n.full=true; n.mux=sm8750ucsi::kMuxUsb3;
    for(unsigned cc : {1u,2u}) {
        auto x=s; auto pan=n;
        x.port.orientation=x.cc=cc;
        pan.orientation=cc-1;
        Rig h; Lease l; HostPolicy p;
        assert(begin(h,x,pan,0,5,l,p)==Result::ready);
        assert(h.cfg==4 && !p.utmiAsPipe && h.regs[4]==cc+1 && h.count==166);
        assert(begin(h,x,pan,0,5,l,p)==Result::rollback && h.claims==1);
        assert(release(h,l,p) && release(h,l,p));
        assert(h.cfg==13 && p.utmiAsPipe && !l.owned && !h.resources);
    }
    for(unsigned i=0;i<=177;++i) {
        Rig h; Lease l; HostPolicy p;
        h.failAt=i;
        assert(begin(h,s,n,0,5,l,p)==Result::skip);
        assert(!h.resources && !l.owned && h.cfg==13 && p.utmiAsPipe);
    }
    Rig h; Lease l; HostPolicy p;
    for(unsigned mux : {0u,2u,3u,4u}) {
        auto pan=n; pan.mux=mux;
        assert(begin(h,s,pan,0,5,l,p)==Result::skip);
    }
    assert(begin(h,s,n,1,5,l,p)==Result::skip);
    assert(begin(h,s,n,0,6,l,p)==Result::skip);
    assert(h.claims==0);
    h.allowed=false;
    assert(begin(h,s,n,0,5,l,p)==Result::skip && !h.resources);
    h.allowed=true; h.ready=false; h.canRelease=false;
    assert(begin(h,s,n,0,5,l,p)==Result::rollback && l.owned);
    h.canRelease=true;
    assert(release(h,l,p) && !l.owned && !h.resources);
    std::puts("Y700 USB3: attach/detach, DP exclusion, stale events, both orientations and 178 interruptions passed");
}
