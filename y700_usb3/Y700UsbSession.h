// SPDX-License-Identifier: BSD-2-Clause-Patent
// Y700 host-only lifecycle. A failed restore must block gadget handback.
// Never vote down a shared rail. Only release votes acquired by this session.
#pragma once
#include "Y700Qmp.h"
#include "DpHw.h"

namespace y700 {
struct Lease {
    SavedClock clock;
    bool owned=false, controls=false, active=false;
};

// A D/F borrower must keep the actual DP notification and assignment.
// Never derive the connector number from the xHCI port number.
inline bool matches(const Session &s, const sm8750ucsi::PortNotification &p,
                    unsigned longEdgePan, uint64_t generation) {
    if (!eligible(s) || generation!=s.generation || longEdgePan>=2 || !p.ok || !p.full ||
        p.port!=longEdgePan || p.orientation>=2 || unsigned(p.orientation)+1!=s.cc) return false;
    if (s.sharedPin)
        return !s.dsp && !p.port && (s.sharedPin==4 || s.sharedPin==6) &&
               p.mux==sm8750ucsi::kMuxUsb3Dp && p.svid==sm8750ucsi::kSvidDp &&
               (p.dp&63u)==s.sharedPin;
    return p.mux==sm8750ucsi::kMuxUsb3 && !p.svid && !p.dp;
}

// Generic operations use offsets in the stock USB PHY window, never DP PHY.
// Caller has already applied the board-specific power/reset sequence and
// checked that the same exclusive clock/DP lease is live. Use read-modify-write.
template<class H> bool common(H &h, const Session &s) {
    using namespace sm8750dp;
    constexpr uint32_t usb=kOvrdUsbReset|kOvrdUsbResetMux;
    constexpr uint32_t dp=kOvrdDpReset|kOvrdDpResetMux;
    const uint32_t lane=kTypecPortSelectMux | (s.cc==2 ? kTypecPortSelectVal : 0);
    auto set=[&](uint32_t off, uint32_t mask, uint32_t bits) {
        return h.valid(s) && h.update32(off,mask,bits);
    };
    // The shared owner has already configured both lanes. USB owns only PCS.
    if (s.sharedPin) return set(kPcs+kPcsPowerDown,1,1);
    return set(kDpComPowerDown,1,1) &&
           set(kDpComResetOvrd,usb|dp,usb|dp) &&
           set(kDpComTypec,kTypecPortSelectMux|kTypecPortSelectVal,lane) &&
           set(kDpComPhyMode,kPhyModeUsb3|kPhyModeDp,kPhyModeUsb3) &&
           set(kDpComResetOvrd,usb,0) &&
           set(kDpComSwi,3,0) && set(kDpComSwReset,1,0) &&
           set(kPcs+kPcsPowerDown,1,1);
}

// Restore clock source before shutting down PCS. No register access on
// loss of ownership. Leave the cleanup markers intact for the owner.
template<class H> bool release(H &h, Lease &l, HostPolicy &p) {
    if (!l.owned) return !l.clock.dirty && !l.controls && !l.active;
    if ((l.clock.dirty || l.controls) && !h.exclusiveClockAccess()) return false;
    if (!restore(h,l.clock)) return false;
    p.utmiAsPipe=true;
    l.active=false;
    if (l.controls) {
        if (!h.canStop() || !h.update32(kPcs+kPcsSwReset,1,1) ||
            !h.canStop() || !h.update32(kPcs+kPcsStart,3,0) ||
            !h.canStop() || !h.update32(kPcs+kPcsPowerDown,1,0)) return false;
        l.controls=false;
    }
    if (!h.restoreResources()) return false;
    l.owned=false;
    return true;
}

// acquire() owns the saved rail/clock/reset snapshot even on partial failure.
// It must reject a live DP client or unknown mux, and must never reset DWC3.
template<class H> Result begin(H &h, const Session &s, const sm8750ucsi::PortNotification &pan,
                               unsigned longEdgePan, uint64_t generation, Lease &l, HostPolicy &p) {
    if (l.owned || l.controls || l.active || l.clock.dirty) return Result::rollback;
    if (!p.utmiAsPipe || !matches(s,pan,longEdgePan,generation) ||
        !h.exclusiveClockAccess() || !h.utmiRunning() ||
        (h.general()&(disable|selectMask))!=selectMask) return Result::skip;
    l.owned=true;
    if (h.acquire(s) && h.valid(s) && h.usbOnlyResetHeld(s)) {
        l.controls=true;
        if (common(h,s) && start(h,s,l.clock,p)==Result::ready) {
            l.active=true;
            return Result::ready;
        }
    }
    return release(h,l,p) ? Result::skip : Result::rollback;
}
}
