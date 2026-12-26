// SPDX-License-Identifier: LicenseRef-MITNC-1.0
#pragma once
#include "DpPort.h"

namespace y700dp {
using namespace sm8750dp;
inline bool mixed(const PortState &p) {
    return p.seen && p.attached && p.dp && p.svid==kSvidDp && p.mux==kMuxUsb3Dp &&
           (p.pin==4 || p.pin==6) && p.orientation<=1 && plugPlan(p).usb3;
}
inline bool route(const PortState &p) {
    const auto plan = plugPlan(p);
    return p.seen && p.attached && p.dp && p.hpd && p.svid == kSvidDp && plan.drive &&
           p.mux == (plan.lanes == 4 ? kMuxDp4 : kMuxUsb3Dp);
}
}
