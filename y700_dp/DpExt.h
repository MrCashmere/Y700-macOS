// SPDX-License-Identifier: LicenseRef-MITNC-1.0
// TB322FC. Board facts from stock/fc-tb322fc-firmware-memory.dts:61 and
// y700_display/board.cpp:6-24. CTA-861 VIC 16 as in DpEdid.h:164.
#pragma once
#include <stdint.h>

namespace erhaidpext {
constexpr const char *kRole = "y700-dp-ext";
constexpr const char *kUuid = "4E474F50-4449-5350-0001-0000000322FC";
constexpr const char *kProductName = "Y700 DisplayPort";
constexpr uint32_t kProductId = 0x322f;
constexpr uint32_t kWidth = 1920, kHeight = 1080;
constexpr uint32_t kWidthMM = 0, kHeightMM = 0; // actual monitor dimensions unknown
constexpr uint32_t kRowBytes = 4 * kWidth;
constexpr uint32_t kMaxSrcRectTotal = 0;
constexpr uint32_t kRefreshHz = 60, kMaxRefreshHz = 60, kMinRefreshHz = 60;
struct Timing {
    uint32_t id, width, height, refreshHz, pixelHz;
    uint32_t hfp, hsync, hbp, vfp, vsync, vbp;
};
constexpr uint32_t kDefaultTimingId = 1000;
constexpr Timing kTimings[] = {
    {kDefaultTimingId, kWidth, kHeight, kRefreshHz, 148500000, 88, 44, 148, 4, 5, 36},
};
constexpr uint32_t kTimingCount = sizeof(kTimings) / sizeof(kTimings[0]);
constexpr const Timing *timingForId(uint32_t id) {
    return id == kDefaultTimingId ? &kTimings[0] : nullptr;
}
constexpr uint64_t kBase = 0xfc800000, kBytes = 0x2b00000, kEnd = kBase + kBytes;
constexpr uint64_t kFramebufferBytes = uint64_t(kRowBytes) * kHeight;
constexpr uint64_t kFramebufferBPhys = (kEnd - kFramebufferBytes) & ~0x3fffULL;
constexpr uint64_t kFramebufferPhys = (kFramebufferBPhys - kFramebufferBytes) & ~0x3fffULL;
constexpr bool validLayout(uint64_t base, uint64_t bytes, uint64_t width,
                           uint64_t height, uint64_t stride, uint64_t depth) {
    return base == kBase && bytes == kBytes && width == 1904 && height == 3040 &&
           stride == 7616 && depth == 32 && base + stride * height <= kFramebufferPhys;
}
constexpr bool frame(uint64_t addr) {
    return addr == kFramebufferPhys || addr == kFramebufferBPhys;
}
static_assert(validLayout(kBase, kBytes, 1904, 3040, 7616, 32));
static_assert(kFramebufferPhys + kFramebufferBytes <= kFramebufferBPhys);
static_assert(kFramebufferBPhys + kFramebufferBytes <= kEnd && kEnd <= 0x100000000ULL);
static_assert(!(kFramebufferPhys & 0x3fff) && !(kFramebufferBPhys & 0x3fff));
} // namespace erhaidpext
