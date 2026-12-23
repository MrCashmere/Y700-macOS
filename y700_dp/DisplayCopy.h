// SPDX-License-Identifier: LicenseRef-MITNC-1.0
#pragma once
#include "GopCompose.h"
#include "DpExt.h"

namespace y700copy {
// The caller retains the prepared IOSurface and performs the normal cache
// maintenance. Skip the intermediate line only for a byte-identical row.
inline bool linearRow(const gopcompose::RowSource &src,bool scaled,
                      uint32_t width,uint32_t height,uint8_t *dst,uint64_t pitch,
                      const gopcompose::Rect &r,int32_t y,bool cursor,
                      const gopcompose::Rect &overlay) {
    if (!dst || !src.bytes || scaled || src.format!=gopcompose::kFormatBGRA ||
        src.width!=width || src.height!=height || !erhaidpext::fits(width,height) ||
        pitch!=uint64_t(width)*4 || src.rowBytes<pitch || src.rowBytes>UINT32_MAX ||
        r.x<0 || r.y<0 || r.empty() || r.right()>width || r.bottom()>height ||
        y<r.y || y>=r.bottom()) return false;
    if (cursor && !overlay.empty() && y>=overlay.y && y<overlay.bottom() &&
        overlay.x<r.right() && r.x<overlay.right()) return false;
    const uint64_t x=uint64_t(r.x)*4;
    memcpy(dst+uint64_t(y)*pitch+x,src.bytes+uint64_t(y)*src.rowBytes+x,size_t(r.w)*4);
    return true;
}
constexpr bool sampleFrame(bool full,bool refresh,bool thumb,uint64_t copies) {
    return full && (thumb || (!refresh && (copies<3 || copies%128==0)));
}
constexpr bool adjacent(uint64_t last,uint64_t current) {
    return last && current && last+1==current;
}
} // namespace y700copy
