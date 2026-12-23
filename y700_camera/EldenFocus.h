// SPDX-License-Identifier: LicenseRef-MITNC-1.0
#pragma once
#include <stdint.h>
namespace erhaicamera {
// One short, bounded centre-contrast pass. Skip one frame after each
// position write and use same-colour horizontal differences in RAW10.
// The score is normalized by scene brightness to reduce AE sensitivity.
struct Focus {
    unsigned step = 0, best = 512, wait = 8;
    uint64_t maximum = 0;
    static uint64_t score(const uint8_t *raw, unsigned stride, unsigned width, unsigned height) {
        if (!raw || width < 32 || height < 16 || (width & 3) || stride < uint64_t(width/4)*5) return 0;
        uint64_t signal = 0, contrast = 0;
        for (unsigned y = height*3/8; y < height*5/8; y += 8) {
            const auto *row = raw + uint64_t(y)*stride;
            for (unsigned i = width*3/32; i < width*5/32; i += 2) {
                const auto *p = row + i*5;
                for (unsigned j = 0; j < 2; ++j) {
                    unsigned a = p[j], b = p[j+2];
                    if (a < 18 || a > 247 || b < 18 || b > 247) continue;
                    signal += a + b - 32;
                    contrast += a > b ? a - b : b - a;
                }
            }
        }
        return signal ? contrast * 65536 / signal : 0;
    }
    template<class S> bool sample(S &sensor, const uint8_t *raw, unsigned stride, unsigned width, unsigned height) {
        constexpr unsigned points[] = {320, 416, 512, 608, 704};
        constexpr unsigned n = sizeof points / sizeof points[0];
        if (step > n) return true;
        if (wait) { --wait; return true; }
        if (step) {
            uint64_t s = score(raw, stride, width, height);
            if (s > maximum) { maximum = s; best = points[step-1]; }
        }
        if (!sensor.focus(step == n ? best : points[step])) return false;
        ++step;
        wait = 1;
        return true;
    }
};
}
