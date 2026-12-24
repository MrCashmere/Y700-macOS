// SPDX-License-Identifier: LicenseRef-MITNC-1.0
#pragma once
#include "DpExt.h"
#include "Layout.h"
#include "DpWindow.h"

namespace y700frame {
// Private synchronous RPC. Both ends keep their own validated mode and
// slot ownership. Read-only ranges are borrowed for the call only.
struct Payload {
    const uint8_t *base = nullptr, *glyph = nullptr;
    uint64_t bytes = 0, glyphBytes = 0, glyphStride = 0;
    y700window::Source direct{};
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
    uint32_t latchedBase = 0;
    bool retryCopy = false;
    uint64_t poolBytes = 0;
};

inline uint64_t cursorOffset(const Image &image) {
    return y700window::supported(image.width,image.height) ? image.bytes : erhaidpext::kCursorOffset;
}
inline bool backing(const Image &image, uint64_t bytes) {
    return image.tiled() && image.offset <= bytes && image.bytes <= bytes - image.offset &&
           image.bytes <= cursorOffset(image) &&
           cursorOffset(image)+y700window::cursorBytes+16384 <= y700window::span;
}
} // namespace y700frame
