// SPDX-License-Identifier: LicenseRef-MITNC-1.0
#pragma once

#include "GpuFrame.h"
#include "Layout.h"

namespace y700frame {
// Only linear data may reach the row copier, including fallback paths.
inline bool rows(const SurfacePlane &plane) {
    return classify(plane).layout == Layout::linear;
}

template<class Check, class Wait>
inline bool ready(GpuFrame &frame, Check readable, Wait wait) {
    if (!frame.surfaces[0] && !frame.surfaces[1]) return true;
    for (auto surface : frame.surfaces)
        if (surface && !readable(surface)) return false;
    return wait(frame);
}
}
