// SPDX-License-Identifier: LicenseRef-MITNC-1.0
#pragma once

#include "GpuFrame.h"
#include "Layout.h"

namespace y700frame {
// A refresh only polls. A submitted swap has a finite budget so a missing
// GPU signal cannot prevent the copy thread from acknowledging stopCopies.
constexpr uint64_t displayDeadline(uint64_t now, uint64_t budget, bool refresh) {
    return refresh || !budget || budget >= UINT64_MAX - now ? now : now + budget;
}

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
