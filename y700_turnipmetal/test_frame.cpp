// SPDX-License-Identifier: LicenseRef-MITNC-1.0
#include "Frame.h"
#include <cassert>
#include <cstdio>
#include <initializer_list>

int main() {
    static_assert(y700frame::panelUpscale(1524,2432));
    static_assert(y700frame::panelUpscale(1524,2432,15020032));
    static_assert(y700frame::panelUpscale(1692,2702,18780160));
    static_assert(!y700frame::panelUpscale(1904,3040));
    static_assert(!y700frame::panelUpscale(2176,3474));
    static_assert(!y700frame::panelUpscale(2538,4054));
    static_assert(!y700frame::panelUpscale(1902,3037));
    static_assert(!y700frame::panelUpscale(1890,3040,23445504));
    using namespace y700frame;
    static_assert(displayDeadline(100, 200, false) == 300);
    static_assert(displayDeadline(100, 200, true) == 100);
    static_assert(displayDeadline(100, 0, false) == 100);
    static_assert(displayDeadline(UINT64_MAX-1, 200, false) == UINT64_MAX-1);
    const SurfacePlane panel{4096,1904,3040,7616,4,1,SurfaceCompressionAgx,1,23445504+4096};
    auto full = classify(panel);
    assert(full.tiled() && full.offset == 4096 && full.flagsBytes == 98304 && full.bytes == 23445504);
    for (auto key : {&SurfacePlane::offset,&SurfacePlane::width,&SurfacePlane::height,&SurfacePlane::bytesPerRow}) {
        auto bad = panel;
        bad.*key = UINT64_MAX;
        assert(classify(bad).layout == Layout::invalid);
    }
    for (auto key : {&SurfacePlane::planes,&SurfacePlane::elementPixels,&SurfacePlane::bytesPerElement}) {
        auto bad = panel;
        bad.*key = 0;
        assert(classify(bad).layout == Layout::invalid);
    }
    auto bad = panel;
    bad.bytesPerRow = 0;
    assert(classify(bad).layout == Layout::invalid);
    for (auto width : {1904u, 3040u, 1920u, 2560u, 3840u}) {
        unsigned height = width == 1904 ? 3040 : width == 3040 ? 1904 : width * 9 / 16;
        SurfacePlane p{0, width, height, width * 4, 4, 1, SurfaceCompressionAgx, 1, UINT32_MAX};
        const auto layout = surfacePixels(p);
        assert(layout.flagsBytesPerRow);
        p.surfaceBytes = layout.offset + surfaceAlign(layout.bytesPerRow * surfaceAlign(height, 16), 4096);
        assert(classify(p).tiled() && !y700frame::rows(p));
        printf("PASS %ux%u UBWC excluded from CPU row reads at %llu bytes, ", width, height, (unsigned long long)p.surfaceBytes);
        --p.surfaceBytes;
        assert(y700frame::rows(p));
        p.surfaceBytes = p.bytesPerRow * height;
        assert(y700frame::rows(p));
        printf("plain rows accepted at %llu bytes\n", (unsigned long long)p.surfaceBytes);
        --p.surfaceBytes;
        assert(!y700frame::rows(p));
        p.surfaceBytes = UINT64_MAX;
        assert(!y700frame::rows(p));
        p.compressionType = SurfaceCompressionUniversal;
        assert(!y700frame::rows(p));
    }
    // Universal compression describes 16x16 tiles in IOSurface. SurfacePixels
    // still resolves the same 4-byte-per-pixel UBWC layout as AGX.
    const SurfacePlane universal{0,3840,2160,217088,1024,256,SurfaceCompressionUniversal,1,33554432};
    const auto universalLayout=classify(universal);
    assert(universalLayout.tiled() && universalLayout.pitch==15360 &&
           universalLayout.flagsPitch==256 && universalLayout.flagsBytes==139264 &&
           universalLayout.bytes==33316864);
    auto tight=universal;
    tight.surfaceBytes=universalLayout.bytes-1;
    assert(!classify(tight).tiled() && !y700frame::rows(tight));
    int base, cursor;
    GpuFrame frame{{&base, &cursor}, 100, 120, 16, 0, 0};
    int reads = 0, waits = 0;
    const void *blocked = &base;
    bool completed = false;
    auto attempt = [&] {
        bool safe = y700frame::ready(frame, [&](const void *s){return s != blocked;},
            [&](GpuFrame &q) {
                assert(q.surfaces[0] == &base && q.surfaces[1] == &cursor);
                assert(q.deadline == 100 && q.wanted == 120 && q.period == 16);
                ++waits;
                return completed;
            });
        if (safe) ++reads;
    };
    attempt();
    blocked = &cursor;
    attempt();
    assert(!waits && !reads);
    blocked = nullptr;
    attempt();
    assert(waits == 1 && !reads);
    completed = true;
    attempt();
    assert(waits == 2 && reads == 1);
    frame.surfaces[0] = frame.surfaces[1] = nullptr;
    attempt();
    assert(waits == 2 && reads == 2);
    puts("PASS base and cursor rejection, timeout, completion and blank frame");
}
