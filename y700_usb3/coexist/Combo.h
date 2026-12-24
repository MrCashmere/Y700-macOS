// SPDX-License-Identifier: BSD-2-Clause-Patent
#pragma once
#include "Shared.h"
#include "../Y700Gen2.h"

namespace y700dock {
namespace hw=sm8750hw;
namespace host=sm8750usbhost;

// Cold D/F setup belongs to the cable, never to xHCI or the display.
// Host and display must both be stopped before closing this transaction.
template<class Hal> class Combo {
    using U=uint32_t;
    static constexpr auto ref=hw::kTcsrUsb3ClkRef;
    static constexpr auto aux=hw::kGcc+hw::kGccUsb3PhyAux;
    static constexpr auto comAux=hw::kGcc+hw::kGccUsb3PhyComAux;
    static constexpr auto pipe=hw::kGcc+hw::kGccUsb3PhyPipe;
    static constexpr auto q=host::kQmp;
    static_assert(host::kDpComPhyMode==0 && host::kDpComSwReset==4 &&
                  host::kDpComPowerDown==8 && host::kDpComSwi==12 &&
                  host::kDpComTypec==16 && host::kDpComResetOvrd==28);
    struct Change { uint64_t addr; U mask,old,value; };
    Change log[10]{};
    unsigned used=0, cc=0;
    uint64_t epoch=0;
    Hal &h;
    const unsigned &revoked;
    bool held() {
        if (!epoch || !h.comboHeld(epoch)) return false;
        auto d=h.rd(hw::kGcc+hw::kGccUsb3PhyGdsc);
        if (d==~0u || !host::gdscOn(d) || (d&hw::kGdscSwCollapse)) return false;
        auto cfg=h.rd(hw::kGcc+hw::kGccUsb3PhyGdsc+hw::kGdscCfgOff);
        return cfg!=~0u && (cfg&hw::kGdscPowerUpComplete);
    }
    bool current() {
        return !__atomic_load_n(&revoked,__ATOMIC_ACQUIRE) && held() && h.comboCurrent(epoch);
    }
    bool branch(uint64_t a) {return (h.rd(a)&(hw::kCbcrClkOff|1u))==1;}
    bool clocks() {
        if (!held()) return false;
        auto v=h.rd(ref);
        return v!=~0u && (v&1) && branch(aux) && branch(comAux);
    }
    bool read(uint64_t a,U &v) {
        if (!held()) return false;
        if (a>=q && a<q+host::kQmpBytes) return clocks() && byteValue(h.rd(a),v);
        v=h.rd(a);
        return v!=~0u;
    }
    bool change(uint64_t a,U mask,U value) {
        U v,after;
        if (!current() || !read(a,v) || used>=10 || (value&~mask)) return false;
        if ((v&mask)==value) return true;
        if (!current()) return false;
        log[used++]={a,mask,v&mask,value};
        h.wr(a,(v&~mask)|value);
        return current() && read(a,after) && (after&mask)==value;
    }
    bool enable(uint64_t a) {
        if (!change(a,1,1)) return false;
        for (unsigned i=0;i<100 && current();i++) {
            if (branch(a)) return true;
            h.delayUs(10);
        }
        return false;
    }
    bool parked() {
        U gate,reset,start;
        return read(pipe,gate) && (gate&(hw::kCbcrClkOff|1u))==hw::kCbcrClkOff &&
               read(q+host::kPcs+host::kPcsSwReset,reset) && reset==1 &&
               read(q+host::kPcs+host::kPcsStart,start) && !start;
    }
public:
    Combo(Hal &hal,const unsigned &cancel):h(hal),revoked(cancel) {}
    bool ready() {
        return current() && clocks() && mixedCom([&](U offset){
            return current() ? h.rd(q+offset) : ~0u;
        },cc);
    }
    bool open(uint64_t ticket,unsigned orientation) {
        using namespace sm8750usbhost;
        if (!ticket || epoch || used || orientation>1) return false;
        epoch=ticket; cc=orientation+1;
        // The board already owns L2D, L3G and the domain. No regulator,
        // domain, DWC3, PIPE, port switch or DP TX writes in this path.
        U gate;
        if (!current() || !h.glueClocked() || !read(pipe,gate) ||
            (gate&(hw::kCbcrClkOff|1u))!=hw::kCbcrClkOff ||
            (h.rd(hw::kQscratch+hw::kQsGeneralCfg)&(y700::selectMask|y700::disable))!=y700::selectMask ||
            !change(ref,1,1) || !enable(aux) || !enable(comAux) || !parked()) return false;
        U mode,reset,over,swi,typec,status;
        if (!read(q+kDpComPhyMode,mode) || mode!=kPhyModeUsb3 ||
            !read(q+kDpComSwReset,reset) || reset!=1 ||
            !read(q+kDpComResetOvrd,over) || over ||
            !read(q+kDpComSwi,swi) || swi ||
            !read(q+kDpComTypec,typec) || (typec&kTypecInvertCc) ||
            !read(q+kPcs+kPcsStatus1,status) || !(status&kPcsPhyStatus)) return false;
        // QMP USB3DP handoff. Put the orientation and both mode bits in
        // place before releasing both sets of overrides and common reset.
        return change(q+kDpComPowerDown,1,1) &&
               change(q+kDpComResetOvrd,15,15) &&
               change(q+kDpComTypec,3,cc+1) &&
               change(q+kDpComPhyMode,3,kPhyModeUsb3|kPhyModeDp) &&
               change(q+kDpComResetOvrd,15,0) &&
               change(q+kDpComSwReset,1,0) && ready();
    }
    bool close() {
        if (used && log[used-1].addr>=q && log[used-1].addr<q+host::kQmpBytes && !parked())
            return false;
        while (used) {
            auto &c=log[used-1];
            U v,after;
            if (!read(c.addr,v)) return false;
            if ((v&c.mask)!=c.old) {
                if ((v&c.mask)!=c.value || !held()) return false;
                h.wr(c.addr,(v&~c.mask)|c.old);
                if (!read(c.addr,after) || (after&c.mask)!=c.old) return false;
            }
            --used;
        }
        epoch=0; cc=0;
        return true;
    }
};
} // namespace y700dock
