// SPDX-License-Identifier: BSD-2-Clause-Patent
#include "Y700Qmp.h"
#include <initializer_list>
#include <cassert>
#include <cstdio>
using namespace y700;

struct Model {
    unsigned transfers=0, failAt=999, elapsed=0, polls=0, lockAt=2;
    bool reset=true, running=false, clock=true, isolated=true;
    uint32_t cfg=0x4009;
    unsigned changes=0, dropAt=999;
    bool exclusiveClockAccess() { return changes<dropAt; }
    uint32_t general() { assert(exclusiveClockAccess()); return cfg; }
    bool utmiRunning() { return true; }
    bool setGeneral(uint32_t next) {
        assert(exclusiveClockAccess() && (next&0x4000));
        if ((cfg^next)&selectMask) assert((cfg&disable) && (next&disable));
        cfg=next; ++changes;
        return true;
    }
    bool valid(const Session &s) { return s.generation==1 && transfers<failAt; }
    bool usbOnlyResetHeld(const Session &) { return reset && isolated; }
    bool write32(uint32_t off, uint32_t value) {
        assert(reset && !running && transfers<166);
        assert(off==tuning[transfers].offset && value==tuning[transfers].value);
        assert(!(off&3) && off>=0x1000 && off<0x2200);
        ++transfers;
        return true;
    }
    bool update32(uint32_t off, uint32_t mask, uint32_t value) {
        if (transfers==166) {
            assert(reset && off==0x1e00 && mask==1 && value==0 && elapsed>=20);
            reset=false;
        } else {
            assert(!reset && transfers==167 && off==0x1e44 && mask==3 && value==3);
            running=true;
        }
        ++transfers;
        return true;
    }
    bool read32(uint32_t off, uint32_t &value) {
        assert(off==0x1e14 && running && !reset);
        value=++polls>=lockAt ? 0 : 64;
        ++transfers;
        return true;
    }
    bool pipeRunning() { return clock; }
    void delayUs(uint32_t us) { elapsed+=us; }
};

int main() {
    Clocks c{};
    Core core{};
    Qmp q{};
    assert(classify(c,core,q)==State::unknown);
    c.phyGdsc=0xfa222800; c.aux=c.comAux=0x08000001; c.pipe=0x88000001;
    c.phyOn=gdscOn(c.phyGdsc) && branchOn(c.aux) && branchOn(c.comAux);
    c.coreOn=core.read=q.read=true;
    q.phyMode=kPhyModeUsb3; q.pcsSwReset=0x01010101; q.pcsStatus1=0x48484848;
    assert(classify(c,core,q)==State::reset);
    q.pcsSwReset=0; q.pcsStart=3;
    assert(classify(c,core,q)==State::starting);
    q.pcsStatus1=0;
    assert(classify(c,core,q)==State::stopped);
    const uint32_t observed=0x0e2802a0;
    assert((observed&kPortPp) && portLinkState(observed)==5 && !linked(3,observed));
    assert(utmiAsPipeBits(0x0d) && !utmiAsPipeBits(0x04));
    c.pipe=1; core.qsGeneral=0x0d;
    assert(classify(c,core,q)==State::highSpeedOnly);
    core.qsGeneral=0;
    assert(classify(c,core,q)==State::pipe);
    assert(!linked(2,3|(4<<10)) && !linked(3,3|(3<<10)));
    assert(linked(3,3|(4<<10)) && linked(3,3|(5<<10)));
    assert(!linked(3,3|(4<<10)|kPortPr) && !linked(3,1|(4<<10)));
    PortView v{};
    v.known=v.connected=v.orientationKnown=v.agree=true;
    v.orientation=1;
    v.vbus=0;
    v.role.role=Role::host;
    Session s{1,1,1,1,1,true,true,true,v};
    for (unsigned port : {1u,2u}) for (unsigned cc : {1u,2u}) {
        auto a=s;
        a.connector=a.routed=a.wiredSS=port;
        a.cc=a.port.orientation=cc;
        Model h;
        if(port==1)assert(prepare(h,a)==Result::ready && h.transfers==170);
        else assert(prepare(h,a)==Result::skip && h.transfers==0);
    }
    auto skip=[](Session a) {
        Model h;
        assert(prepare(h,a)==Result::skip && !h.transfers);
    };
    auto a=s; a.wiredSS=0; skip(a);
    a=s; a.routed=2; skip(a);
    a=s; a.connector=2; skip(a);
    a=s; a.fresh=false; skip(a);
    a=s; a.port.agree=false; skip(a);
    a=s; a.cc=2; skip(a);
    a=s; a.isolated=false; skip(a);
    a=s; a.halted=false; skip(a);
    a=s; a.port.connected=false; skip(a);
    a=s; a.port.role.role=Role::device; skip(a);
    a=s; a.generation=2; skip(a);
    for(unsigned i=0; i<=170; ++i) {
        Model h;
        h.failAt=i;
        assert(prepare(h,s)==(i ? Result::rollback : Result::skip));
        assert(h.transfers==i);
    }
    Model h;
    h.lockAt=999;
    assert(prepare(h,s)==Result::rollback && h.polls==50 && h.elapsed==10020);
    h=Model{}; h.clock=false;
    assert(prepare(h,s)==Result::rollback);
    h=Model{}; h.isolated=false;
    assert(prepare(h,s)==Result::skip && !h.transfers);
    for (unsigned loss=0; loss<=4; ++loss) {
        Model phy;
        SavedClock saved;
        HostPolicy policy;
        phy.dropAt=loss;
        auto result=start(phy,s,saved,policy);
        if (loss==0) assert(result==Result::skip && !phy.transfers);
        else if (loss<4) assert(result==Result::rollback && !restore(phy,saved));
        else assert(result==Result::ready && phy.cfg==0x4000 && !policy.utmiAsPipe);
        phy.dropAt=999;
        assert(restore(phy,saved) && !saved.dirty && phy.cfg==0x4009);
    }
    for (unsigned fault : {1u, 100u, 168u}) {
        Model phy;
        SavedClock saved;
        HostPolicy policy;
        phy.failAt=fault;
        assert(start(phy,s,saved,policy)==Result::rollback);
        assert(phy.changes==0 && policy.utmiAsPipe && !saved.dirty);
    }
    std::puts("Clock selection / rollback and Y700 survey replay passed");
    std::puts("Y700 QMP: eligible routes, conflict skips, 171 interruptions, timeout and missing PIPE passed");
}
