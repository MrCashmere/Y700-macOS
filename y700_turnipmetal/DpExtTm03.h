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
constexpr uint32_t kMaxWidth = 3840, kMaxHeight = 2160;
constexpr uint32_t kWidthMM = 0, kHeightMM = 0; // actual monitor dimensions unknown
constexpr uint32_t kRowBytes = 4 * kWidth;
constexpr uint32_t kMaxSrcRectTotal = 0;
constexpr uint32_t kRefreshHz = 60, kMaxRefreshHz = 240, kMinRefreshHz = 24;
struct Timing {
    uint32_t id, width, height, refreshHz, pixelHz;
    uint32_t hfp, hsync, hbp, vfp, vsync, vbp;
    uint32_t polarity = 3;
    constexpr bool operator==(const Timing &) const = default;
};
// RGB565 is a storage format only. The DP wire stays RGB 8:8:8.
constexpr bool rgb565(uint32_t width, uint32_t height) {
    return width == 3840 && height == 2160;
}
constexpr uint32_t scanoutPitch(uint32_t width, uint32_t height) {
    return width * (rgb565(width,height) ? 2u : 4u);
}
// RGB565 is only the linear fallback storage format for 4K.  It does not
// make the DPU run at two pixels per clock: upstream's hardware-verified 4K
// path uses two mixers at one pixel per clock (594 MHz for 4K60).
constexpr bool wideBus(const Timing &t) {
    return t.pixelHz > 600000000;
}
// As in msm/dpu_encoder_phys_vid.c, fold the DP porches before
// converting horizontal timing from wire pixels to INTF clock ticks.
// The controller MSA and TU calculations must still use the original.
constexpr Timing busTiming(Timing t) {
    if (wideBus(t)) {
        t.hbp = (t.hbp + t.hfp) / 2;
        t.vbp += t.vfp;
        t.hfp = t.vfp = 0;
        t.hsync /= 2;
        t.width /= 2;
        t.pixelHz /= 2;
    }
    return t;
}
constexpr uint32_t kDefaultTimingId = 1000;
constexpr uint32_t kLimit = 16;
// Sent only between the DP worker and the external IOMFB. No pointers or
// monitor identity. A generation binds a menu to its trained link.
struct Catalog {
    uint32_t generation = 0, count = 0, activeId = 0;
    Timing items[kLimit]{};
    const Timing *find(uint32_t id) const {
        if (!id || count > kLimit) return nullptr;
        for (uint32_t i=0; i<count; ++i)
            if (items[i].id == id) return &items[i];
        return nullptr;
    }
    uint32_t minHz() const {
        if (!count || count > kLimit) return kRefreshHz;
        uint32_t hz = items[0].refreshHz;
        for (uint32_t i=1; i<count; ++i)
            if (items[i].refreshHz < hz) hz=items[i].refreshHz;
        return hz;
    }
    uint32_t maxHz() const {
        if (!count || count > kLimit) return kRefreshHz;
        uint32_t hz = items[0].refreshHz;
        for (uint32_t i=1; i<count; ++i)
            if (items[i].refreshHz > hz) hz=items[i].refreshHz;
        return hz;
    }
};
constexpr Timing kTimings[] = {
    {kDefaultTimingId, kWidth, kHeight, kRefreshHz, 148500000, 88, 44, 148, 4, 5, 36},
};
constexpr uint32_t kTimingCount = sizeof(kTimings) / sizeof(kTimings[0]);
constexpr const Timing *timingForId(uint32_t id) {
    return id == kDefaultTimingId ? &kTimings[0] : nullptr;
}
constexpr uint64_t kBase = 0xfc800000, kBytes = 0x2b00000, kEnd = kBase + kBytes;
constexpr uint64_t kFramebufferBytes = uint64_t(kRowBytes) * kHeight;
#ifdef Y700_TURNIP_DP
// Offline lab only. Keep every layout of one frame within its own slot.
constexpr uint64_t kCursorOffset = 0x804000; // 1080p flags + padded tiles, rounded to 16 KiB
constexpr uint32_t kCursorSide = 512;
constexpr uint64_t kSlotBytes = kCursorOffset + kCursorSide * kCursorSide * 4;
#else
constexpr uint64_t kSlotBytes = kFramebufferBytes;
#endif
constexpr uint64_t kFramebufferBPhys = (kEnd - kSlotBytes) & ~0x3fffULL;
constexpr uint64_t kFramebufferPhys = (kFramebufferBPhys - kSlotBytes) & ~0x3fffULL;
static_assert(kBase + 7616ull * 3040 <= kFramebufferPhys);
constexpr uint64_t kMappingBytes = kEnd - kFramebufferPhys;
constexpr bool fits(uint32_t w, uint32_t h) {
    return w >= 640 && h >= 480 && ((w <= 2560 && h <= 1440) || rgb565(w,h)) &&
           !(w & 15) && uint64_t(scanoutPitch(w,h))*h <= kMappingBytes;
}
constexpr bool doubleBuffered(uint32_t w, uint32_t h) {
    return fits(w,h) && w <= kWidth && h <= kHeight &&
           uint64_t(w)*h*4 <= kFramebufferBytes;
}
static_assert(fits(2560,1440) && !doubleBuffered(2560,1440));
static_assert(doubleBuffered(1920,1080) && fits(3840,2160) && !doubleBuffered(3840,2160));
static_assert(uint64_t(scanoutPitch(3840,2160))*2160 == 2*kFramebufferBytes);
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
