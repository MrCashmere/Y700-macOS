// SPDX-License-Identifier: LicenseRef-MITNC-1.0
#pragma once
#include "Layout.h"

namespace y700shot {
// Private DPU -> panel callback only. A normal stride fits in 16 bits.
// Neither the V5 flip request nor the public sysctl reply uses this tag.
constexpr uint32_t tagged = 1u << 31;
constexpr uint32_t width = 1904, height = 3040, pitch = 7680;
constexpr uint32_t meta = 98304, payload = 23445504;

template<class Target>
inline bool locate(const Target &t, uint64_t slot, uint64_t length, uint64_t &offset) {
    if (t.flags < slot || t.base < t.flags || t.base - t.flags != meta ||
        t.flagsStride != 128 || t.stride != pitch || t.sourceX || t.sourceY ||
        t.sourceWidth != width || t.sourceHeight != height) return false;
    offset = t.flags - slot;
    return !(offset % 4096) && offset <= length && payload <= length - offset;
}

inline bool matches(const y700frame::Image &image, uint64_t length, uint64_t offset,
                    uint32_t stride, uint32_t w, uint32_t h) {
    return image.tiled() && w == width && h == height && image.width == w && image.height == h &&
        stride == (tagged | pitch) && image.pitch == pitch && image.flagsPitch == 128 &&
        image.flagsBytes == meta && image.bytes == payload && image.offset == offset &&
        offset <= length && payload <= length - offset;
}
}
