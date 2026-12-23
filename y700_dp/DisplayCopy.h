// SPDX-License-Identifier: LicenseRef-MITNC-1.0
#pragma once
#include "GopCompose.h"
#include "DpExt.h"

namespace y700copy {
// IOSurfaces, colour conversion, scaling and cursor composition stay BGRA.
// Only the final WC store changes on wide modes. The DMA unpacker expects
// little-endian R5:G6:B5 and ignores the alpha lane.
constexpr uint16_t pack565(uint32_t bgra) {
    return uint16_t(((bgra>>8)&0xf800u)|((bgra>>5)&0x7e0u)|((bgra>>3)&0x1fu));
}
constexpr uint32_t expand565(uint16_t pixel) {
    const unsigned r=pixel>>11, g=(pixel>>5)&63, b=pixel&31;
    return 0xff000000u | ((r<<3 | r>>2)<<16) | ((g<<2 | g>>4)<<8) | (b<<3 | b>>2);
}
// -mgeneral-regs-only: handle two pixels in independent 32-bit lanes.
inline uint32_t pair565(const uint8_t *src) {
    uint64_t v;
    __builtin_memcpy(&v,src,sizeof(v));
    const uint64_t rgb=((v>>8)&0x0000f8000000f800ull) |
                       ((v>>5)&0x000007e0000007e0ull) |
                       ((v>>3)&0x0000001f0000001full);
    return uint32_t(rgb | rgb>>16);
}
inline void store565(uint8_t *dst,const uint8_t *src,unsigned pixels) {
    // Damage and pointer rectangles need not start or end on a word.
    auto one = [&] {
        uint32_t bgra;
        __builtin_memcpy(&bgra,src,sizeof(bgra));
        const auto word=pack565(bgra);
        __builtin_memcpy(dst,&word,sizeof(word));
        dst+=2; src+=4; --pixels;
    };
    while(pixels && (uintptr_t(dst)&7)) one();
    while(pixels>=4) {
        const uint64_t word=pair565(src) | uint64_t(pair565(src+8))<<32;
        __builtin_memcpy(dst,&word,sizeof(word));
        dst+=8; src+=16; pixels-=4;
    }
    while(pixels) one();
}
constexpr bool scanoutFits(uint32_t width,uint32_t height,uint64_t pitch,bool back) {
    if(!erhaidpext::fits(width,height) || pitch!=erhaidpext::scanoutPitch(width,height))
        return false;
    if(erhaidpext::rgb565(width,height))
        return !back && pitch==uint64_t(width)*2 &&
               pitch*height+16384<=erhaidpext::kMappingBytes;
    return pitch==uint64_t(width)*4 &&
           (back ? erhaidpext::doubleBuffered(width,height) &&
                   pitch*height<=erhaidpext::kFramebufferBytes :
                   pitch*height<=erhaidpext::kMappingBytes);
}
// src starts at pixel zero of this row. A rejected write is never retried
// as an unconditional 32-bit copy, including cursor-only and forced refresh.
inline bool writeRow(uint8_t *dst,uint64_t pitch,uint32_t width,uint32_t height,
                     const gopcompose::Rect &r,int32_t y,const uint8_t *src) {
    if(!dst || !src || !scanoutFits(width,height,pitch,false) ||
       r.x<0 || r.y<0 || r.empty() || r.right()>width || r.bottom()>height ||
       y<r.y || y>=r.bottom())return false;
    dst+=uint64_t(y)*pitch;
    src+=uint64_t(r.x)*4;
    if(erhaidpext::rgb565(width,height))
        store565(dst+uint64_t(r.x)*2,src,unsigned(r.w));
    else
        memcpy(dst+uint64_t(r.x)*4,src,size_t(r.w)*4);
    return true;
}
// Skip the intermediate line only for an unscaled BGRA row without overlay.
inline bool linearRow(const gopcompose::RowSource &src,bool scaled,
                      uint32_t width,uint32_t height,uint8_t *dst,uint64_t pitch,
                      const gopcompose::Rect &r,int32_t y,bool cursor,
                      const gopcompose::Rect &overlay) {
    if (!dst || !src.bytes || scaled || src.format!=gopcompose::kFormatBGRA ||
        src.width!=width || src.height!=height || !erhaidpext::fits(width,height) ||
        src.rowBytes<uint64_t(width)*4 || src.rowBytes>UINT32_MAX ||
        r.x<0 || r.y<0 || r.empty() || r.right()>width || r.bottom()>height ||
        y<r.y || y>=r.bottom()) return false;
    if (cursor && !overlay.empty() && y>=overlay.y && y<overlay.bottom() &&
        overlay.x<r.right() && r.x<overlay.right()) return false;
    return writeRow(dst,pitch,width,height,r,y,src.bytes+uint64_t(y)*src.rowBytes);
}
constexpr bool sampleFrame(bool full,bool refresh,bool thumb,uint64_t copies) {
    return full && (thumb || (!refresh && (copies<3 || copies%128==0)));
}
constexpr bool adjacent(uint64_t last,uint64_t current) {
    return last && current && last+1==current;
}
} // namespace y700copy
