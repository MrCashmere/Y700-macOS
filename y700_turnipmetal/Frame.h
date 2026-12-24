// SPDX-License-Identifier: LicenseRef-MITNC-1.0
#pragma once

#include "GpuFrame.h"
#include "SurfacePixels.h"

namespace y700frame {
// The I DPU and DP copier both consume linear rows. Use the producer's
// allocation test, including the flag plane, before exposing any pixels.
inline bool rows(const SurfacePlane &plane) {
    if (!plane.compressionType) return true;
    if (plane.compressionType != SurfaceCompressionAgx || plane.planes != 1 ||
        plane.bytesPerElement != 4 || plane.elementPixels != 1 ||
        !plane.width || !plane.height || plane.width > 16384 || plane.height > 16384 ||
        plane.bytesPerRow < 4 * plane.width || plane.offset > plane.surfaceBytes ||
        plane.surfaceBytes > UINT32_MAX ||
        plane.height > (plane.surfaceBytes - plane.offset) / plane.bytesPerRow)
        return false;
    return !surfacePixels(plane).flagsBytesPerRow;
}

template<class Check, class Wait>
inline bool ready(GpuFrame &frame, Check readable, Wait wait) {
    if (!frame.surfaces[0] && !frame.surfaces[1]) return true;
    for (auto surface : frame.surfaces)
        if (surface && !readable(surface)) return false;
    return wait(frame);
}
}
