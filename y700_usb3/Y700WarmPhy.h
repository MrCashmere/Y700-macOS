// SPDX-License-Identifier: BSD-2-Clause-Patent
// Only borrow an already powered, reset-held USB3 PHY. Never change a shared
// regulator, GDSC, reset line, DP lane, or a clock parent in this path.
// Bus = upstream KernelHal + the board owner's tryPin/unpin/pinned/current.
// tryPin is atomic: on success it keeps the existing L2D and L3G votes,
// domain, USB-only ownership and clock configuration stable until unpin.
// Failure transfers no resources. current must also check the cable epoch.
#pragma once
#include "Y700Route.h"
namespace y700 {
namespace hw = sm8750hw;
constexpr uint32_t pipeParent=0x39070; // GCC_USB3_PRIM_PHY_PIPE_CLK_SRC[1:0]
struct Field { uint32_t off, mask; };
constexpr Field savedFields[]={
    {kDpComPowerDown,1}, {kDpComResetOvrd,15}, {kDpComTypec,3},
    {kDpComPhyMode,3}, {kDpComSwi,3}, {kDpComSwReset,1},
    {kPcs+kPcsPowerDown,1}
};
constexpr unsigned fieldCount=sizeof(savedFields)/sizeof(Field);

template<class Bus> bool haltedDevice(Bus &bus) {
    // Do not interpret an inaccessible DSTS (all ones) as a halted device.
    if (!bus.glueClocked() || !knownIp(bus.rd(hw::kDwc3+kGsnpsid))) return false;
    const auto gctl=bus.rd(hw::kDwc3+kGctl);
    if (prtcap(gctl)!=kPrtcapDevice || (gctl&kGctlCoreSoftReset)) return false;
    if (bus.rd(hw::kDwc3+kDctl)&(kDctlRunStop|kDctlCsftrst)) return false;
    const auto status=bus.rd(hw::kDwc3+kDsts);
    return status!=~0u && (status&kDstsDevCtrlHlt);
}

template<class Bus> struct WarmPhy {
    Bus &bus;
    bool pinned=false, saved=false;
    uint32_t before[fieldCount]={};
    unsigned words=0, glue=0, firstSaved=0;
    uint32_t gcc(uint32_t off) {return bus.rd(hw::kGcc+off);}
    bool running(uint32_t off) {
        const auto branch=gcc(off);
        return (branch&hw::kCbcrClkEnable) && branchOn(branch);
    }
    bool exclusiveClockAccess() {
        return haltedDevice(bus);
    }
    bool clocks() {
        if (!pinned || !bus.pinned()) return false;
        const uint32_t domain=gcc(hw::kGccUsb3PhyGdsc);
        const uint32_t ref=bus.rd(hw::kTcsrUsb3ClkRef);
        const uint32_t pipe=gcc(hw::kGccUsb3PhyPipe);
        return gdscOn(domain) && !(domain&hw::kGdscSwCollapse) &&
            running(hw::kGccUsb3PhyAux) && running(hw::kGccUsb3PhyComAux) &&
            ref!=~0u && (ref&1) && !(gcc(pipeParent)&3) &&
            pipe!=~0u && (pipe&hw::kCbcrClkEnable);
    }
    bool utmiRunning() {return running(hw::kGccUsb30MockUtmi);}
    bool pipeRunning() {return clocks() && running(hw::kGccUsb3PhyPipe);}
    void delayUs(unsigned us) {bus.delayUs(us);}
    uint32_t general() {return bus.rd(hw::kQscratch+hw::kQsGeneralCfg);}
    bool setGeneral(uint32_t v) {
        return pinned && bus.pinned() && exclusiveClockAccess() &&
               glueStore(bus,hw::kQsGeneralCfg,v,words,glue);
    }
    bool canStop() {return exclusiveClockAccess() && clocks();}
    bool valid(const Session &s) {return canStop() && bus.current(s);}
    bool read32(uint32_t off,uint32_t &value) {
        if ((off&3) || off>=0x3000 || !canStop()) return false;
        const uint32_t raw=bus.rd(kQmp+off);
        value=raw&255u;
        // COM/PCS are byte-wide. On TB322FC a read may replicate the
        // low byte on every lane. Never write those replicas back.
        return value!=255 && (raw==value || raw==value*0x01010101u);
    }
    bool write32(uint32_t off, uint32_t value) {
        // Called only for entries from the checked stock table.
        if ((off&3) || off<0x1000 || off>=0x2200 || value>0xff || !canStop()) return false;
        bus.wr(kQmp+off,value);
        return true;
    }
    bool update32(uint32_t off,uint32_t mask,uint32_t bits) {
        uint32_t old,check;
        if (!saved || (bits&~mask) || !read32(off,old) || !canStop()) return false;
        bus.wr(kQmp+off,(old&~mask)|bits);
        return read32(off,check) && (check&mask)==bits;
    }
    bool usbOnlyResetHeld(const Session &s) {
        uint32_t mode,reset,start,typec;
        return valid(s) && read32(kDpComPhyMode,mode) &&
            mode==(s.sharedPin ? kPhyModeUsb3|kPhyModeDp : kPhyModeUsb3) &&
            read32(kDpComTypec,typec) && !(typec&kTypecInvertCc) &&
            (!s.sharedPin || (typec&3)==s.cc+1) &&
            read32(kPcs+kPcsSwReset,reset) && (reset&1) &&
            read32(kPcs+kPcsStart,start) && !(start&3);
    }
    bool acquire(const Session &s) {
        if (pinned || !bus.tryPin(s)) return false;
        pinned=true;
        if (!usbOnlyResetHeld(s)) return false;
        static_assert(savedFields[fieldCount-1].off==kPcs+kPcsPowerDown);
        firstSaved=s.sharedPin ? fieldCount-1 : 0;
        for(unsigned i=firstSaved; i<fieldCount; ++i) {
            uint32_t v;
            if(!read32(savedFields[i].off,v)) return false;
            if ((savedFields[i].off==kDpComResetOvrd || savedFields[i].off==kDpComSwi) && v)
                return false; // foreign override, before our own USB-only setup
            before[i]=v&savedFields[i].mask;
        }
        saved=true;
        return true;
    }
    bool restoreResources() {
        if (!pinned) return true;
        // PCS must be stopped before common controls are returned. Static
        // tuning words remain inert behind reset; never read undocumented
        // tuning words or touch the DP register region to fabricate a restore.
        if (saved) {
            for(unsigned i=fieldCount;i-- > firstSaved;)
                if (!update32(savedFields[i].off,savedFields[i].mask,before[i])) return false;
            saved=false;
        }
        if (!bus.unpin()) return false;
        pinned=false;
        return true;
    }
};

// The application must stop Apple xHCI before leave(). If safe is false,
// the caller may not reclaim the controller. A missing SS witness simply
// preserves the project USB2 hostSwitch path and incurs no PHY stores.
template<class Bus> struct HostSession {
    WarmPhy<Bus> phy;
    Lease lease{};
    HostPolicy policy{};
    SwitchResult sw{};
    bool safe=true, live=false;
    explicit HostSession(Bus &h):phy{h} {}
    bool leave() {
        if (live || sw.stores) {
            // If the switch failed inside device soft reset, preserve the
            // clock/PHY loan and wait for reset completion before rollback.
            if (!live && (!phy.bus.glueClocked() ||
                (prtcap(phy.bus.rd(hw::kDwc3+kGctl))==kPrtcapDevice &&
                 !phy.exclusiveClockAccess()))) return safe=false;
            if (!backToDevice(phy.bus,sw,policy).ok) return safe=false;
            sw={};
            live=false;
        }
        return safe=release(phy,lease,policy);
    }
    bool enter(const Route &r, uint64_t now, unsigned selected, unsigned mapped,
               unsigned gpioCC, bool exclusive, const HostPolicy &base, bool ssOnly=false) {
        if (!safe || live || lease.owned) return false;
        policy=base;
        Session s{};
        if (r.session(s,now,selected,phy.exclusiveClockAccess(),exclusive,gpioCC)) {
            auto rc=begin(phy,s,r.witnesses.pan,mapped,r.epoch,lease,policy);
            if (rc==Result::rollback) return safe=false;
            if (ssOnly && rc!=Result::ready) return false;
            if (!phy.bus.current(s) || (rc==Result::ready && (!phy.valid(s) || !phy.pipeRunning()))) {
                safe=release(phy,lease,policy);
                return false;
            }
        }
        if (ssOnly && !lease.active) return false;
        sw=hostSwitch(phy.bus,policy);
        if (!sw.ok) {leave(); return false;}
        live=true;
        return true;
    }
};
}
