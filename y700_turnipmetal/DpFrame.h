// SPDX-License-Identifier: LicenseRef-MITNC-1.0
#pragma once
#include "DpExt.h"
#include "Layout.h"

namespace y700frame {
// Private synchronous RPC. Both ends keep their own validated mode and
// slot ownership. Read-only ranges are borrowed for the call only.
struct Payload {
    const uint8_t *base = nullptr, *glyph = nullptr;
    uint64_t bytes = 0, glyphBytes = 0, glyphStride = 0;
};
struct Cursor {
    uint32_t x = 0, y = 0, width = 0, height = 0;
    bool valid(uint32_t w, uint32_t h) const {
        if (!width || !height) return !width && !height && !x && !y;
        return width <= erhaidpext::kCursorSide && height <= erhaidpext::kCursorSide &&
               x < w && y < h && width <= w - x && height <= h - y;
    }
};
struct Present {
    uint32_t width, height;
    bool tiled = false;
    Cursor cursor{};
    bool poll = false;  // poll a timed out flush without submitting it twice
    bool queued = false, decoderFault = false;
    uint32_t latchUs = 0;
    Payload source{};
};

inline bool backing(const Image &image, uint64_t bytes) {
    return image.tiled() && image.offset <= bytes && image.bytes <= bytes - image.offset &&
           image.bytes <= erhaidpext::kCursorOffset;
}
} // namespace y700frame
