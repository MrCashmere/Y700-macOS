// SPDX-License-Identifier: LicenseRef-MITNC-1.0
#pragma once
#include "UsbSleep.h"
#include "Sm8750DpHw.h"

extern "C" uint32_t y700_dp_usb_config();

namespace y700dp {
// QMP v8 COM and USB PCS expose byte-wide values. The TB322FC bus
// replicates the low byte on all four lanes (e.g. 0x01010101).
constexpr bool qmpByte(uint32_t value) {
    return (value&255)!=255 && (value<=255 || value==(value&255)*0x01010101u);
}
struct ComboState {
    uint32_t mode,reset,swi,ovrd,pipe,pcsReset,pcsStatus,pcsStart,usb;
    bool allowCold(unsigned lanes,bool usb3) const {
        using namespace sm8750hw;
        constexpr unsigned utmi=kQsPipeUtmiClkSel|kQsPipe3PhystatusSw;
        return lanes==4 && !usb3 && qmpByte(mode) && (mode&255)==1 &&
               qmpByte(reset) && (reset&255)==1 && !swi && !ovrd &&
               pipe!=~0u && (pipe&kCbcrClkOff) && qmpByte(pcsReset) &&
               (pcsReset&255)==1 && qmpByte(pcsStatus) && (pcsStatus&0x40) &&
               !pcsStart && (usb&(utmi|kQsPipeUtmiClkDis))==utmi;
    }
};

// Enter with COM and USB PCS in reset, DWC3 on UTMI, and no active PIPE.
// The DP-only case keeps USB3 in reset. Never change the USB PCS or PIPE.
template<class Write,class Read>
bool startCold(Write wr,Read rd,uint32_t typec) {
    using namespace sm8750dp;
    constexpr unsigned holdUsb=kOvrdUsbReset|kOvrdUsbResetMux;
    wr(kHwComPowerDown,kHwComPowerOn);
    wr(kHwComResetOvrd,holdUsb|kOvrdDpReset|kOvrdDpResetMux);
    wr(kHwComTypec,typec);
    wr(kHwComPhyMode,kHwQmpModeDp);
    wr(kHwComResetOvrd,holdUsb);
    wr(kHwComSwi,0u);
    wr(kHwComSwReset,0u);
    auto matches=[&](unsigned reg,unsigned mask,unsigned expected) {
        uint32_t v=rd(reg);
        return qmpByte(v) && (v&mask)==expected;
    };
    return matches(kHwComSwReset,1,0) && matches(kHwComPhyMode,7,kHwQmpModeDp) &&
           matches(kHwComResetOvrd,15,holdUsb) && matches(kHwComTypec,3,typec) &&
           matches(kHwComSwi,3,0) && matches(kHwComPowerDown,1,kHwComPowerOn);
}

template<class Write>
void restoreCold(Write wr,uint32_t typec,uint32_t power) {
    using namespace sm8750dp;
    // allowCold only accepted reset=1, mode=USB3, SWI=override=0.
    wr(kHwComSwReset,1u);
    wr(kHwComSwi,0u);
    wr(kHwComTypec,typec&255);
    wr(kHwComPhyMode,kHwQmpModeUsb3);
    wr(kHwComResetOvrd,0u);
    wr(kHwComPowerDown,power&255);
}

// Same read gate as Sm8750Dpu/DpuPanel.h sleepStatus. A software-voted
// branch under hardware gating can report CLK_OFF while idle. Check the
// parent before accessing DISPCC, then both the MDSS AHB and MDP core.
constexpr uint32_t kGccDisplayAhb = 0x27004, kDisplayMdp = 0x8010;
constexpr bool clockAccessible(uint32_t cbcr) {
    return cbcr != ~0u && (!(cbcr & (1u << 31)) || (cbcr & 3u) == 3u);
}
constexpr bool displayAvailable(uint32_t gdsc, uint32_t ahb, uint32_t mdp) {
    return gdsc != ~0u && (gdsc & (1u << 31)) && clockAccessible(ahb) && clockAccessible(mdp);
}

// The shared owner performs the reverse operation in sleepPowerDown, after
// its DP power child is quiescent. Never SW_COLLAPSE a PWRSTS_RET_ON domain.
// Only the USB3 part of sleepPowerUp is applicable on a DP plug.
template<class H> bool phyPower(H &h) {
    using namespace sm8750hw;
    const uint32_t ref = h.tcsrUsb3();
    if (ref == ~0u) return false;
    if (!(ref & 1u)) h.tcsrUsb3Write(ref | 1u);
    if (!(h.tcsrUsb3() & 1u)) return false;
    const auto gdsc = kGccUsb3PhyGdsc;
    const uint32_t g = h.gcc(gdsc);
    if (g == ~0u) return false;
    if (!sm8750usb::gdscIsOn(h, gdsc) || (g & kGdscSwCollapse))
        sm8750usb::uncollapseGdsc(h, gdsc);
    return sm8750usb::waitGdscState(h, gdsc, true) && !(h.gcc(gdsc) & kGdscSwCollapse);
}
} // namespace y700dp
