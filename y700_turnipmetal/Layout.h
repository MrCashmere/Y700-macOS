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
    constexpr bool tiled() const { return layout == Layout::ubwc; }
};

// Metal's Texture.mm, GOP and V5 all end the span at the last visible
// pixel. Only the preceding rows need their full pitch, including padding.
constexpr bool bgraRowsFit(const SurfacePlane &p) {
    if (!p.width || !p.height || p.width > p.bytesPerRow / 4 ||
        p.bytesPerElement != 4 || p.elementPixels != 1 || p.offset > p.surfaceBytes)
        return false;
    const auto room = p.surfaceBytes - p.offset, row = 4 * p.width;
    return row <= room && p.height - 1 <= (room - row) / p.bytesPerRow;
}

// Match the shared SurfacePixels contract. A compressed plane may describe
// whole tiles (Universal: 16x16 elements) or individual pixels (AGX). The
// helper decides whether the allocation holds UBWC or plain rows. Test all
// arithmetic bounds before calling it.
constexpr Image classify(const SurfacePlane &p) {
    if (!p.compressionType)
        return p.planes <= 1 && bgraRowsFit(p) ? Image{Layout::linear} : Image{};
    if (p.planes != 1 || !p.bytesPerElement || !p.elementPixels ||
        !p.width || !p.height || p.width > 8192 || p.height > 8192 ||
        p.offset > p.surfaceBytes || p.surfaceBytes > UINT32_MAX)
        return {};
    if (p.compressionType == SurfaceCompressionAgx) {
        if (p.bytesPerElement != 4 || p.elementPixels != 1 || !p.bytesPerRow || p.bytesPerRow > UINT32_MAX)
            return {};
    } else if (p.compressionType != SurfaceCompressionUniversal &&
               p.compressionType != SurfaceCompressionUniversalLossy && p.compressionType != SurfaceCompressionHtpc)
        return {};
    const auto pixels = surfacePixels(p);
    if (!pixels.flagsBytesPerRow) {
        // A Universal/HTPC tile description without room for UBWC is
        // never a plain CPU-readable frame.
        return p.compressionType == SurfaceCompressionAgx && bgraRowsFit(p) ? Image{Layout::linear} : Image{};
    }
    const auto bytes = pixels.flagsBytes + surfaceAlign(pixels.bytesPerRow * surfaceAlign(p.height, 16), 4096);
    if (pixels.bytesPerPixel != 4 || bytes > p.surfaceBytes - p.offset ||
        pixels.offset != p.offset + pixels.flagsBytes)
        return {};
    return {Layout::ubwc, uint32_t(p.width), uint32_t(p.height), uint32_t(pixels.bytesPerRow),
            pixels.flagsBytesPerRow, p.offset, pixels.flagsBytes, bytes};
}

constexpr Image native(uint32_t width, uint32_t height) {
    return classify({0, width, height, uint64_t(width)*4, 4, 1, SurfaceCompressionAgx, 1, UINT32_MAX});
}

// Keep the native display vote at every refresh rate. No vertical
// downsampling, at most 2x enlargement, and allow six extra RGB samples
// on each side of the seam. Never charge less than the full tiled layout.
constexpr unsigned seamSamples = 6;
constexpr bool panelUpscale(uint64_t w, uint64_t h, uint64_t tiledBytes = 0) {
    if (w < 952 || w > 1904 || (w & 1u) || h < 1520 || h > 3040) return false;
    if (tiledBytes && tiledBytes < native(uint32_t(w), uint32_t(h)).bytes) return false;
    return (tiledBytes ? tiledBytes : w*h*4) <= 1904ull*3040*4 - 2*seamSamples*h*4;
}
}
