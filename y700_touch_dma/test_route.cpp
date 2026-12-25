// SPDX-License-Identifier: BSD-2-Clause-Patent
#include <cassert>
#include <cstdio>
#include <cstring>
#include <initializer_list>
#include "Y700Native.cpp"
#include "Packet.h"
#include "TouchNative.h"
#include "TouchInject.h"
#include "PanelState.h"
#include "DisplayGeometry.h"
using namespace erhaitouch;

static uint8_t data[256];
static unsigned rawCount, reports, liveBuffers, cancelled;
static unsigned long length;
static int endpoint;
static bool down;
static uint64_t tick = 100;
static Finger direct[10];
static NativeRouter native;

extern "C" uint64_t mach_absolute_time() { return tick; }
extern "C" void absolutetime_to_nanoseconds(uint64_t v, uint64_t *o) { *o = v; }
extern "C" void IOLog(const char *, ...) {}
extern "C" bool markInternal(void *d, const char *key, bool value) {
    assert(d == &endpoint && !strcmp(key, "Built-In") && value);
    return true;
}
extern "C" void *copyBuffer(const void *bytes, unsigned long n, unsigned dir, bool contiguous) {
    assert(!dir && !contiguous && n <= sizeof(data) && !liveBuffers);
    ++liveBuffers;
    length = n;
    return memcpy(data, bytes, n);
}
extern "C" int handle(void *dev, void *b, unsigned type, unsigned opts) {
    assert(dev == &endpoint && b == data && !type && !opts && liveBuffers == 1);
    assert((length == 10 && data[0] == 1) || (length == 6 && data[0] == 2));
    down = data[1] & 1;
    ++reports;
    return 0;
}
extern "C" void release(void *b) {
    assert(b == data && liveBuffers == 1);
    --liveBuffers;
}

// Deliberately much smaller than either production layout. ASan catches
// any return to the prebuilt core's pen pointer or in-range byte offsets.
struct ErhaiTouchHID {
    uint8_t penReport[10]{};
    void *pen = &endpoint;
    int requestRotation(uint64_t degrees) { return degrees == 270 ? 0 : -1; }
    void processContacts(const InjectPoint *pts, unsigned n) {
        NativeContact contacts[10]{};
        assert(n <= 10);
        for (unsigned i = 0; i < n; ++i) {
            const auto &p = pts[i];
            direct[i] = {p.id, uint8_t(p.palm), p.px, p.py};
            contacts[i] = {p.id, p.palm, p.px, p.py};
        }
        NativeOut out{};
        nativeUpdate(native, contacts, n, Y7_PANEL_W, Y7_PANEL_H, out);
        rawCount = n;
    }
    void deliverNative(const NativeOut &out) {
        assert(out.count == 2 && (out.report[0][1] & kSlotUntouch));
        ++cancelled;
    }
};
static ErhaiTouchHID core, *instance = &core;
#include "Route.inc"
#include "TestTouchMap.h"

int main() {
    uint8_t pen[115]{};
    auto *desc = y7_descriptor(pen, sizeof(pen), 0, &endpoint);
    assert(length == sizeof(pen) + sizeof(y7::mouse) && !memcmp(data + sizeof(pen), y7::mouse, sizeof(y7::mouse)));
    release(desc);
    assert(!y7_configure(instance, 270) && y7_configure(instance, 42) == -1);
    testTouchMap();
    uint8_t empty[120]{};
    // Decode both wire formats, dropping duplicates, wrong status and
    // contacts beyond the last physical pixel.
    uint8_t narrow[120]{9, 118, 189, 255, 0, 0, 10, 0, 0, 0, 0, 0, 17, 119, 0, 0, 0, 0, 27};
    y7source::report(instance, narrow, false);
    assert(rawCount == 1 && direct[0].x == 1903 && direct[0].y == 3039);
    y7source::report(instance, empty, false);
    const auto panel = panelRequest(y7pack({461,315,1059,595}), 1, 0);
    assert(!y7_configure(instance, panel));
    uint8_t wide[120]{9, 0x25, 0x26, 0x3b, 0x56, 0, 17, 0, 0, 0, 0};
    y7source::report(instance, wide, true);
    assert(down && rawCount == 1 && direct[0].id == 2);
    NativeOut cancel{};
    nativeCancel(native, cancel);
    y7_cancel(instance, &cancel);
    assert(!down && cancelled == 1 && !router.seen && !liveBuffers);
    y7source::report(instance, wide, true);
    assert(down);
    y7_cancel(instance, nullptr);
    assert(!down && cancelled == 1 && !router.seen && !liveBuffers);
    puts("PASS Y700 source bridge: 12/16-bit frames, keyboard + direct, cancel with/without screen");
}
