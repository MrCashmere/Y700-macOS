// SPDX-License-Identifier: LicenseRef-MITNC-1.0
#pragma once
#include "UsbSleep.h"

namespace y700dp {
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
