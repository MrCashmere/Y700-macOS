// SPDX-License-Identifier: LicenseRef-MITNC-1.0
#pragma once
#include <stdint.h>

namespace y700window {
// Two private IOVAs under L1[0]. Never use them as a physical framebuffer.
constexpr uint32_t first = 0x22000000, span = 34u << 20, count = 2;
constexpr uint32_t base(unsigned i) { return first + i*span; }
constexpr uint32_t l3 = span >> 21, ptes = span >> 12;
constexpr uint32_t cursorBytes = 512u*512*4;
constexpr bool supported(uint32_t w, uint32_t h) {
    return (w == 2560 && h == 1440) || (w == 3840 && h == 2160);
}
constexpr int index(uint32_t addr) { return addr == first ? 0 : addr == base(1) ? 1 : -1; }
static_assert(!(first % (2u<<20)) && !(span % (2u<<20)) && base(count) <= (1u<<30));
}

// Called only by Sm8750DpOut under its scanout lock. The provider owns the
// descriptors until CTL1 has retired both windows, including delayed latches.
extern "C" uint8_t *y700_dp_window_begin(uint32_t width, uint32_t height, unsigned index);
extern "C" bool y700_dp_window_publish(unsigned index);
extern "C" bool y700_dp_windows_retire();
