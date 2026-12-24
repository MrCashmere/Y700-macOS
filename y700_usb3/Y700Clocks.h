// SPDX-License-Identifier: BSD-2-Clause-Patent
// USB-only clock transaction. SM8750 GCC parent map 12: PHY=0, XO=2.
// No rail, GDSC, controller reset, DP PLL, SBU or connector switch writes.
#pragma once
#include "Y700WarmPhy.h"

namespace y700 {
// The platform owner serializes the loan against DP, sleep and both USB
// connectors, and holds the regulator/domain votes until unpin succeeds.
// current() can become false during the loan. pinned() MUST outlive it:
// unplug cancels forward progress but does not remove the cleanup grant.
template<class Owner> struct ClockBus {
    Owner &io;
    explicit ClockBus(Owner &o):io(o) {}
    ClockBus(const ClockBus&)=delete;
    ClockBus& operator=(const ClockBus&)=delete;
    uint32_t rd(uint64_t pa) { return io.rd(pa); }
    void wr(uint64_t pa,uint32_t v) { io.wr(pa,v); }
    void delayUs(unsigned us) { io.delayUs(us); }
    void sleepMs(unsigned ms) { io.sleepMs(ms); }
    bool glueClocked() { return (!held || pinned()) && io.glueClocked(); }

    static constexpr uint64_t pipe=hw::kGcc+hw::kGccUsb3PhyPipe;
    static constexpr uint64_t parent=hw::kGcc+pipeParent;
    static constexpr uint32_t off=hw::kCbcrClkOff;
    struct Change { uint64_t pa; uint32_t mask, before; };
    Change changes[5]{};
    unsigned used=0;
    bool held=false, enabled=false;

    bool pinned() { return held && io.pinned(); }
    bool current(const Session &s) { return enabled && pinned() && io.current(s); }
    bool powered() {
        if (!pinned() || !glueClocked()) return false;
        const auto g=rd(hw::kGcc+hw::kGccUsb3PhyGdsc);
        return gdscOn(g) && !(g&hw::kGdscSwCollapse);
    }
    bool deviceStopped() {
        return powered() && haltedDevice(*this) &&
            (rd(hw::kQscratch+hw::kQsGeneralCfg)&(selectMask|disable))==selectMask;
    }
    bool pipeParked() {
        const auto v=rd(pipe);
        return (v&(off|hw::kCbcrClkEnable))==off;
    }
    // Record before the store, since a posted write can land after a bad read.
    bool set(const Session &s, uint64_t pa,uint32_t mask,uint32_t target) {
        if (!deviceStopped() || !io.current(s)) return false;
        const auto v=rd(pa);
        if (v==~0u) return false;
        if ((v&mask)==target) return true;
        if (used==5 || (pa==parent && !pipeParked())) return false;
        if (!io.current(s) || !deviceStopped()) return false;
        changes[used++]={pa,mask,v&mask};
        wr(pa,(v&~mask)|target);
        if (!powered()) return false;
        const auto after=rd(pa);
        return after!=~0u && (after&mask)==target;
    }
    bool aux(const Session &s,uint32_t offset) {
        const auto pa=hw::kGcc+offset;
        if (!set(s,pa,1,1)) return false;
        for (unsigned i=0;i<100;++i) {
            if (!powered() || !io.current(s)) break;
            auto v=rd(pa);
            if (v==~0u || !(v&1)) break;
            if (!(v&off)) return true;
            delayUs(10);
        }
        return false;
    }
    bool enable(const Session &s) {
        // The G boot survey has GDSC on, but ref, both AUX branches
        // and PIPE disabled. Do not probe QMP through unclocked AUX.
        if (!deviceStopped() || !io.current(s)) return false;
        const auto src=rd(parent)&3;
        if (src!=0 && (src!=2 || !pipeParked())) return false;
        if (s.sharedPin) {
            // Never acquire or undo AUX or REF on behalf of a DP borrower.
            constexpr uint32_t auxBranches[]={hw::kGccUsb3PhyAux,hw::kGccUsb3PhyComAux};
            for (auto offset : auxBranches) {
                const auto gate=rd(hw::kGcc+offset);
                if (!(gate&1) || (gate&off)) return false;
            }
            const auto ref=rd(hw::kTcsrUsb3ClkRef);
            if (ref==~0u || !(ref&1) || !pipeParked()) return false;
        } else if (!set(s,hw::kTcsrUsb3ClkRef,1,1) ||
            !aux(s,hw::kGccUsb3PhyAux) || !aux(s,hw::kGccUsb3PhyComAux))
            return false;
        // Reject DP/USB4, live PCS or foreign overrides before touching
        // the PIPE mux. Only a USB PHY held in reset may be programmed.
        auto byte=[&](unsigned offset,unsigned expected) {
            if (!deviceStopped() || !io.current(s)) return false;
            const auto v=rd(kQmp+offset);
            return v==expected || v==expected*0x01010101u;
        };
        if (!byte(kDpComPhyMode,s.sharedPin ? kPhyModeUsb3|kPhyModeDp : kPhyModeUsb3) ||
            !byte(kDpComSwReset,s.sharedPin ? 0 : 1) || !byte(kDpComResetOvrd,0) ||
            !byte(kDpComSwi,0) || !byte(kPcs+kPcsSwReset,1) || !byte(kPcs+kPcsStart,0))
            return false;
        const auto status=rd(kQmp+kPcs+kPcsStatus1);
        const auto low=status&255;
        if (!(low&kPcsPhyStatus) || low==255 || (status!=low && status!=low*0x01010101u))
            return false;
        // Clock voting precedes starting the PCS. The PIPE branch can
        // legitimately report CLK_OFF until after the PHY is started.
        return (rd(parent)&3)==src && set(s,parent,3,0) && set(s,pipe,1,1);
    }
    // Reserve before the first HAL read, so withdraw() can safely cancel
    // an unclaimed offer even if the other worker has already entered start().
    bool reserve(const Session &s) {
        if (held || used || !eligible(s) || !io.tryPin(s)) return false;
        held=true;
        return true;
    }
    bool tryPin(const Session &s) {
        if (!pinned() || enabled || used || !io.current(s)) return false;
        enabled=enable(s);
        // Ownership has transferred even on a partial clock failure.
        // WarmPhy rejects !current and invokes unpin via release().
        return true;
    }
    bool unpin() {
        if (!held) return false;
        enabled=false;
        while (used) {
            const Change &c=changes[used-1];
            if (!deviceStopped()) return false;
            if (c.pa==parent && !pipeParked()) return false;
            auto val=rd(c.pa);
            if (val==~0u) return false;
            if ((val&c.mask)!=c.before)
                wr(c.pa,(val&~c.mask)|c.before);
            if (!pinned()) return false;
            auto check=rd(c.pa);
            if (check==~0u || (check&c.mask)!=c.before) return false;
            if (c.pa==pipe && !c.before) {
                for (unsigned i=0;i<100 && pinned() && !pipeParked();++i) delayUs(10);
                if (!pinned() || !pipeParked()) return false;
            }
            --used;
        }
        if (!pinned() || !io.unpin()) return false;
        held=false;
        return true;
    }
};
} // namespace y700
