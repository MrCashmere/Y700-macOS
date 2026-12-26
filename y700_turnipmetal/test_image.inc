// SPDX-License-Identifier: LicenseRef-MITNC-1.0
// Keep plane 0 independent of the IOSurface header. Metal addresses the
// plane, while GOP uses the header for BGRA and plane 0 for &BGA.
#include "../y700-macos/drivers/soc/display/NativeGopDisplay/GopCompose.h"

namespace image_test {
using namespace y700frame;
struct IOSurface {
    uint32_t format = gopcompose::kFormatBGRA, count = 1, compression = 0;
    uint64_t w = 1524, h = 2432, pitch = 6144, offset = 0, size = 6144 * 2432;
    uint64_t planeW = w, planeH = h, planePitch = pitch, planeOffset = offset, element = 4;
    uint32_t ew = 1, eh = 1;
};
static auto ioSurfacePixelFormat(const IOSurface *s) { return s->format; }
static auto ioSurfacePlaneCount(const IOSurface *s) { return s->count; }
static auto ioSurfaceWidth(const IOSurface *s) { return s->w; }
static auto ioSurfaceHeight(const IOSurface *s) { return s->h; }
static auto ioSurfaceBytesPerRow(const IOSurface *s) { return s->pitch; }
static auto ioSurfaceBaseOffset(const IOSurface *s) { return s->offset; }
static auto ioSurfaceAllocSize(const IOSurface *s) { return s->size; }
static auto ioSurfaceCompressionTypeOfPlane(const IOSurface *s, int) { assert(s->count); return s->compression; }
static auto ioSurfacePlaneWidth(const IOSurface *s, int) { return s->planeW; }
static auto ioSurfacePlaneHeight(const IOSurface *s, int) { return s->planeH; }
static auto ioSurfacePlaneBytesPerRow(const IOSurface *s, int) { return s->planePitch; }
static auto ioSurfacePlaneOffset(const IOSurface *s, int) { return s->planeOffset; }
static auto ioSurfacePlaneBytesPerElement(const IOSurface *s, int) { return s->element; }
static auto ioSurfacePlaneElementWidth(const IOSurface *s, int) { return s->ew; }
static auto ioSurfacePlaneElementHeight(const IOSurface *s, int) { return s->eh; }
#include "Image.inc"

static void exercise() {
    IOSurface s;
    const auto layout = [&] { return y700Image(&s).layout; };
    assert(y700Image(nullptr).layout == Layout::linear);
    for (auto count : {0u, 1u}) {
        s.count = count;
        for (auto pitch : {6096u, 6144u}) {
            s.pitch = s.planePitch = pitch;
            s.size = (s.h - 1) * pitch + s.w * 4;
            assert(layout() == Layout::linear);
            --s.size;
            assert(layout() == Layout::invalid);
        }
    }
    s.size = 15020032;
    s.format = kUbwc;
    assert(layout() == Layout::invalid); // V5-only, even with room for flags
    s.format = gopcompose::kFormatBGRA;
    assert(layout() == Layout::linear);
    s.planeW = 1536;
    assert(layout() == Layout::linear); // 1524 visible pixels, 6144-byte rows
    s.planeW = 1522;
    assert(layout() == Layout::invalid);
    s.planeW = s.w;
    s.planePitch = 6096;
    assert(layout() == Layout::invalid);
    s.planePitch = 6144;
    s.planeOffset = 4096;
    assert(layout() == Layout::invalid);
    s.offset = 4096;
    assert(layout() == Layout::linear);

    s.format = gopcompose::kFormatBGRALossless;
    s.count = 0;
    assert(layout() == Layout::invalid);
    s.count = 2;
    assert(layout() == Layout::invalid);
    s.count = 1;
    s.offset = 0;
    s.pitch = s.w; // the top-level row is not the pixel pitch for &BGA
    s.size = s.planeOffset + (s.h - 1) * s.planePitch + s.w * 4;
    for (auto type : {0u, unsigned(SurfaceCompressionAgx)}) {
        s.compression = type;
        assert(gopcompose::surfaceRowsFit(s.size, s.planeOffset, s.planePitch, s.w * 4, s.h));
        assert(layout() == Layout::linear);
        --s.size;
        assert(layout() == Layout::invalid);
        ++s.size;
        for (auto field : {&IOSurface::planeW, &IOSurface::planeH, &IOSurface::element}) {
            --(s.*field);
            assert(layout() == Layout::invalid);
            ++(s.*field);
        }
        s.ew = s.eh = 2;
        assert(layout() == Layout::invalid);
        s.ew = s.eh = 1;
    }
    // Using the visible size in SurfacePixels would put flags in the
    // first 77824 bytes. The actual 1536 x 2448 plane holds plain rows.
    s.planeW = 1536;
    s.planeH = 2448;
    s.size = s.planeOffset + s.planePitch * s.planeH;
    assert(s.size - s.planeOffset > native(1524,2432).bytes);
    assert(s.size - s.planeOffset < native(1536,2448).bytes);
    assert(layout() == Layout::linear);
    s.size = s.planeOffset + native(1536,2448).bytes;
    assert(layout() == Layout::invalid);
    s.planeW = s.w;
    s.planeH = s.h;
    s.size = s.planeOffset + 15020032;
    s.planePitch = 6096;
    auto tile = y700Image(&s);
    assert(tile.tiled() && tile.offset == 4096 && tile.flagsPitch == 128 && tile.flagsBytes == 77824);
    assert(tile.pitch == 6144 && tile.bytes == 15020032);
    --s.size;
    assert(layout() == Layout::linear);
    ++s.size;
    s.compression = UINT32_MAX;
    assert(layout() == Layout::invalid);
    s.compression = SurfaceCompressionAgx;
    s.element = 16;
    s.ew = s.eh = 2;
    assert(layout() == Layout::invalid);
    puts("PASS IOSurface header vs plane, private tag, final visible pixel and UBWC threshold");
}
} // namespace image_test
