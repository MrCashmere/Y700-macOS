// SPDX-License-Identifier: BSD-2-Clause-Patent
#pragma once
#include "DpuScale.h"
#include "DpuHw.h"

namespace sm8750dpu::panelScale {
// Use the same QSEED planner for verification. Compare stable configuration
// only: the LUT is banked and its swap command is not a status register.
template<class Read> struct Compare {
    Read &read;
    uint64_t base;
    bool ok = true;
    void wr(uint64_t pa, uint32_t expected) {
        const auto off = pa - base;
        if (!ok || off == scale::kLutCtrl || off >= 0xa00 + scale::kLutY) return;
        const auto actual = read(pa);
        // SRC_OP_MODE also carries the per-surface UBWC decoder bit.
        ok = off == kOpMode ? actual != ~0u && (actual & scale::kPixelExtension) : actual == expected;
    }
};

template<class Read> bool matches(Read read, uint32_t width, uint32_t height) {
    static_assert(kPanelWidth == 1904 && kPanelHeight == 3040);
    if (width < 952 || width > kPanelWidth || (width & 1) ||
        height < 1520 || height > kPanelHeight || (width == kPanelWidth && height == kPanelHeight))
        return false;
    for (unsigned i=0; i<2; ++i) {
        const uint64_t b = kMdp + kPipes[i].base;
        scale::Saved dst{};
        dst.x = i * 952;
        dst.w = 952;
        dst.h = kPanelHeight;
        if (read(b+kOutXy) != dst.x || read(b+kOutSize) != (dst.h << 16 | dst.w)) return false;
        Compare<Read> check{read, b};
        if (scale::program(check, b, dst, width, height, kPanelWidth, kPanelHeight, 0, 0) >= scale::kSepLuts ||
            !check.ok) return false;
    }
    return true;
}
} // namespace sm8750dpu::panelScale
