// SPDX-License-Identifier: BSD-2-Clause-Patent
#pragma once
#include "UsbSleep.h"

namespace y700dp {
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
