// SPDX-License-Identifier: LicenseRef-MITNC-1.0
#pragma once
#include "SurfacePixels.h"

namespace y700frame {
// Private V5 request format. An unmodified consumer rejects it as unknown.
// The offset points at metadata, not the tiled pixels immediately after it.
constexpr uint32_t kUbwc = 0x55425743u;
enum class Layout { invalid, linear, ubwc };

struct Image {
    Layout layout = Layout::invalid;
    uint32_t width = 0, height = 0, pitch = 0, flagsPitch = 0;
    uint64_t offset = 0, flagsBytes = 0, bytes = 0;
    bool tiled() const { return layout == Layout::ubwc; }
};

// Match Texture.mm exactly for the one compressed format accepted by this
// board. Test all arithmetic bounds before calling the shared layout helper.
inline Image classify(const SurfacePlane &p) {
    if (!p.compressionType) return {Layout::linear};
    if (p.compressionType != SurfaceCompressionAgx || p.planes != 1 ||
        p.bytesPerElement != 4 || p.elementPixels != 1 ||
        !p.width || !p.height || p.width > 8192 || p.height > 8192 ||
        p.bytesPerRow < 4*p.width || p.offset > p.surfaceBytes ||
        p.surfaceBytes > UINT32_MAX || p.height > (p.surfaceBytes - p.offset) / p.bytesPerRow)
        return {};
    const auto pixels = surfacePixels(p);
    if (!pixels.flagsBytesPerRow) return {Layout::linear};
    const auto bytes = pixels.flagsBytes + surfaceAlign(pixels.bytesPerRow * surfaceAlign(p.height, 16), 4096);
    if (bytes > p.surfaceBytes - p.offset || pixels.offset != p.offset + pixels.flagsBytes)
        return {};
    return {Layout::ubwc, uint32_t(p.width), uint32_t(p.height), uint32_t(pixels.bytesPerRow),
            pixels.flagsBytesPerRow, p.offset, pixels.flagsBytes, bytes};
}

inline Image native(uint32_t width, uint32_t height) {
    return classify({0, width, height, uint64_t(width)*4, 4, 1, SurfaceCompressionAgx, 1, UINT32_MAX});
}
}
