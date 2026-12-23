// SPDX-License-Identifier: BSD-2-Clause-Patent
#pragma once
#include <stdint.h>

// The keyboard uses a fixed logical grid. The separate mirror viewport
// is in rotated panel pixels. Both are top-left, right/bottom exclusive.
#define Y7_TAG UINT64_C(0x5937000000000000)
#define Y7_PEN_TAG UINT64_C(0x5938000000000000)
#define Y7_VIEW_CLEAR UINT64_C(0x5960000000000000)
#define Y7_TTL_NS UINT64_C(1800000000)
enum { Y7_W = 1520, Y7_H = 952, Y7_PANEL_W = 1904, Y7_PANEL_H = 3040 };
typedef struct { unsigned left, top, right, bottom; } Y7Rect;
static inline int y7valid(Y7Rect r) {
    return r.left < r.right && r.top < r.bottom && r.right <= Y7_W && r.bottom <= Y7_H
        && r.right-r.left >= 24 && r.bottom-r.top >= 16;
}
// A stale accessibility frame can cover almost the whole desktop after
// a display change. Prefer native touch for unusually large overlays.
static inline int y7keyboard(Y7Rect r) {
    return y7valid(r) && (r.right-r.left)*(r.bottom-r.top)*4 < 3u*Y7_W*Y7_H;
}
static inline uint64_t y7pack(Y7Rect r) {
    return Y7_TAG | (uint64_t)r.left<<36 | (uint64_t)r.top<<24 | (uint64_t)r.right<<12 | r.bottom;
}
static inline Y7Rect y7unpack(uint64_t v) {
    Y7Rect r={(unsigned)(v>>36)&4095, (unsigned)(v>>24)&4095,
              (unsigned)(v>>12)&4095, (unsigned)v&4095};
    return r;
}
