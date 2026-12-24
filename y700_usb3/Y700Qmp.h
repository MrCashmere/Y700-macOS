// SPDX-License-Identifier: BSD-2-Clause-Patent
// TB322FC. Only the table + PCS portion of USB3 startup. No physical MMIO backend.
// The caller owns clocks, rails, exclusive USB-only routing, orientation and reset.
// The order of operations follows the board DT and Linux qmp_combo_usb_power_on.
#pragma once
#include "PortRole.h"
#include "XhciHost.h"

namespace y700 {
using namespace sm8750usbhost;
struct Reg { uint16_t offset; uint8_t value; };
constexpr Reg tuning[] = {
#include "stock_phy.inc"
};
static_assert(sizeof(tuning)/sizeof(Reg)==166);
static_assert(kQmp==0x88e8000 && kPcs+kPcsStatus1==0x1e14 &&
              kPcs+kPcsSwReset==0x1e00 && kPcs+kPcsStart==0x1e44);
struct Session {
    unsigned connector, routed, wiredSS, cc;
    uint64_t generation;
    bool isolated, halted, fresh;
    PortView port;
    unsigned dsp=~0u;
    // Only a coordinated long-edge D/F session may borrow a running COM.
    unsigned sharedPin=0;
};
inline bool eligible(const Session &s) {
    return s.connector==1 && s.connector==s.routed &&
           s.connector==s.wiredSS && s.generation && s.isolated && s.halted &&
           hostGate(s.fresh,s.port) && s.port.orientationKnown && s.port.agree &&
           s.port.orientation==s.cc && (s.cc==1 || s.cc==2);
}

enum class Result { skip, rollback, ready };
// h.valid checks the same connection, mux, ownership, power and clock votes.
// Once any write is attempted, the owner must restore its resource snapshot
// before retrying USB2. Never touch DP PHY or switch PIPE on a partial pass.
template<class H> Result prepare(H &h, const Session &s) {
    if (!eligible(s) || !h.valid(s) || !h.usbOnlyResetHeld(s)) return Result::skip;
    for (auto r : tuning) {
        if (!h.valid(s) || !h.write32(r.offset, r.value)) return Result::rollback;
    }
    h.delayUs(20);
    if (!h.valid(s) || !h.update32(kPcs+kPcsSwReset,1,0) ||
        !h.valid(s) || !h.update32(kPcs+kPcsStart,3,3)) return Result::rollback;
    for (unsigned i=0; i<50; ++i) {
        uint32_t status;
        if (!h.valid(s) || !h.read32(kPcs+kPcsStatus1,status)) return Result::rollback;
        // The branch's CLK_OFF can lag PCS lock. Wait for both within
        // the same deadline, checking cable ownership after every delay.
        if (!(status & kPcsPhyStatus) && h.valid(s) && h.pipeRunning())
            return Result::ready;
        h.delayUs(200);
    }
    return Result::rollback;
}
}

namespace y700 {
// Read the existing host survey without mistaking a powered register
// interface for an active data link. The initial Y700 boot survey is a
// device-mode snapshot and may precede the gadget's UTMI clock selection.
enum class State { unknown, reset, starting, stopped, highSpeedOnly, pipe };
inline State classify(const Clocks &c, const Core &core, const Qmp &q) {
    using namespace sm8750hw;
    if (!c.coreOn || !c.phyOn || !core.read || !q.read ||
        (q.phyMode & (kPhyModeUsb3|kPhyModeDp)) != kPhyModeUsb3) return State::unknown;
    if (q.pcsSwReset&1) return State::reset;
    if ((q.pcsStart&3)!=3 || (q.pcsStatus1&kPcsPhyStatus)) return State::starting;
    if (!branchOn(c.pipe) || (core.qsGeneral&kQsPipeUtmiClkDis)) return State::stopped;
    if (utmiAsPipeBits(core.qsGeneral)) return State::highSpeedOnly;
    if (core.qsGeneral&(kQsPipeUtmiClkSel|kQsPipe3PhystatusSw)) return State::unknown;
    return State::pipe;
}

// xHCI port status provides a separate confirmation from the PHY.
inline bool linked(unsigned protocolMajor, uint32_t portsc) {
    return protocolMajor==3 && (portsc&(kPortCcs|kPortPed|kPortPr|kPortOca))==(kPortCcs|kPortPed)
           && (portSpeed(portsc)==4 || portSpeed(portsc)==5);
}
}

namespace y700 {
// Model the missing transition BEFORE hostSwitch. Turning off utmiAsPipe in
// HostPolicy alone cannot clear the bits inherited from Sm8750Dwc3.
// Caller must keep the controller halted and exclusively owned, and restore
// the previous selection on rollback AND before relinquishing the host.
struct SavedClock { uint32_t bits=0; bool dirty=false; };
constexpr uint32_t selectMask=sm8750hw::kQsPipeUtmiClkSel|sm8750hw::kQsPipe3PhystatusSw;
constexpr uint32_t disable=sm8750hw::kQsPipeUtmiClkDis;
template<class H,class Granted> bool switchClock(H &h, uint32_t bits,Granted granted) {
    for (unsigned phase=0; phase<3; ++phase) {
        if (!granted() || !h.exclusiveClockAccess()) return false;
        uint32_t cfg=h.general();
        if (cfg==~0u) return false;
        if (phase==0) cfg|=disable;
        else if (!(cfg&disable)) return false;
        else if (phase==1) cfg=(cfg&~selectMask)|bits;
        else if ((cfg&selectMask)!=bits) return false;
        else cfg&=~disable;
        if (!granted() || !h.exclusiveClockAccess() || !h.setGeneral(cfg)) return false;
        if (phase!=2) h.delayUs(100);
    }
    return h.exclusiveClockAccess() && (h.general()&(disable|selectMask))==bits;
}
template<class H> bool switchClock(H &h,uint32_t bits) {
    // Restoration requires the retained cleanup lease, even after unplug.
    return switchClock(h,bits,[]{return true;});
}
template<class H> bool restore(H &h, SavedClock &saved) {
    if (!saved.dirty) return true;
    if (!h.utmiRunning() || !switchClock(h,saved.bits)) return false;
    saved.dirty=false;
    return true;
}
template<class H> Result start(H &h, const Session &s, SavedClock &saved, HostPolicy &policy) {
    if (saved.dirty) return Result::rollback;
    if (!policy.utmiAsPipe || !eligible(s) || !h.valid(s) || !h.exclusiveClockAccess() ||
        !h.utmiRunning()) return Result::skip;
    auto before=h.general()&(disable|selectMask);
    if (before!=selectMask) return Result::skip;
    auto result=prepare(h,s);
    if (result!=Result::ready) return result;
    if (!h.valid(s) || !h.exclusiveClockAccess() ||
        (h.general()&(disable|selectMask))!=before) return Result::rollback;
    saved={before,true};
    if (!switchClock(h,0,[&]{return h.valid(s) && h.pipeRunning();}) ||
        !h.valid(s) || !h.pipeRunning()) return Result::rollback;
    policy.utmiAsPipe=false;
    return Result::ready;
}
}
