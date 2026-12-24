// SPDX-License-Identifier: LicenseRef-MITNC-1.0
#include "Frame.h"
#include <cassert>
#include <cstdio>
#include <initializer_list>

int main() {
    for (auto width : {1904u, 3040u, 1920u, 2560u, 3840u}) {
        unsigned height = width == 1904 ? 3040 : width == 3040 ? 1904 : width * 9 / 16;
        SurfacePlane p{0, width, height, width * 4, 4, 1, SurfaceCompressionAgx, 1, UINT32_MAX};
        const auto layout = surfacePixels(p);
        assert(layout.flagsBytesPerRow);
        p.surfaceBytes = layout.offset + surfaceAlign(layout.bytesPerRow * surfaceAlign(height, 16), 4096);
        assert(!y700frame::rows(p));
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
