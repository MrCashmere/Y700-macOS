// SPDX-License-Identifier: LicenseRef-MITNC-1.0
#pragma once
#include <stdint.h>

namespace y700window {
// Two copy slots followed by two IOSurface slots under L1[0].
constexpr uint32_t first = 0x22000000, span = 34u << 20, count = 2;
constexpr unsigned total = count*2;
constexpr uint32_t base(unsigned i) { return first + i*span; }
constexpr uint32_t l3 = span >> 21, ptes = span >> 12;
constexpr uint32_t cursorBytes = 512u*512*4;
constexpr bool supported(uint32_t w, uint32_t h) {
    return (w == 2560 && h == 1440) || (w == 3840 && h == 2160);
}
constexpr int index(uint32_t addr) { return addr == first ? 0 : addr == base(1) ? 1 : -1; }
constexpr uint32_t direct(unsigned i) { return base(count+i); }
constexpr int directIndex(uint32_t addr) { return addr == direct(0) ? 0 : addr == direct(1) ? 1 : -1; }
static_assert(!(first % (2u<<20)) && !(span % (2u<<20)) && base(total) <= (1u<<30));
struct Source {
    void *surface = nullptr, *memory = nullptr;
    uint64_t offset = 0;
};
// retained means this new, never-submitted mapping still needs unpin.
// blocked alone never authorizes a caller to release an existing slot.
enum class Pin : uint32_t { ready, copy, blocked, retained };
}

// Called only by Sm8750DpOut under its scanout lock. The provider owns the
// descriptors until CTL1 has retired both windows, including delayed latches.
extern "C" uint8_t *y700_dp_window_begin(uint32_t width, uint32_t height, unsigned index);
extern "C" bool y700_dp_window_publish(unsigned index);
extern "C" bool y700_dp_window_live(uint32_t addr, uint32_t width, uint32_t height);
extern "C" uint64_t y700_dp_pool_bytes();
extern "C" y700window::Pin y700_dp_pin(uint32_t w, uint32_t h, unsigned index, const y700window::Source *);
extern "C" bool y700_dp_unpin(unsigned index);
extern "C" bool y700_dp_windows_retire();
