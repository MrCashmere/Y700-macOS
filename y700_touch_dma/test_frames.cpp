// SPDX-License-Identifier: BSD-2-Clause-Patent
// Replay actual controller service, checksum, pen, touch and pointer dispatch.
// The SPI frame, IRQ latch, firmware loader and HID sinks are simulated.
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
#include "StylusHid.h"
#include "ErhaiTouchWake.h"
#include "ErhaiBoard.h"
#include "FcTouchImage.h"
#include "FirmwareFixture.h"
using namespace erhaitouch;
using namespace erhai;

static uint8_t buffer[10], flags[3];
static unsigned submissions, tipDowns, tipUps;
extern "C" uint64_t mach_absolute_time() { return 100; }
extern "C" void absolutetime_to_nanoseconds(uint64_t v, uint64_t *out) { *out = v; }
extern "C" void IOLog(const char *, ...) {}
extern "C" bool markInternal(void *, const char *, bool) { return true; }
extern "C" void *copyBuffer(const void *p, unsigned long n, unsigned, bool) {
    assert(n == 10 || n == 6);
    return memcpy(buffer, p, n);
}
extern "C" int handle(void *, void *p, unsigned, unsigned) {
    const auto *b = static_cast<uint8_t *>(p);
    assert(b[0] == 1 || b[0] == 2);
    if ((flags[b[0]] ^ b[1]) & 1) {
        if (b[1] & 1) ++tipDowns;
        else ++tipUps;
    }
    flags[b[0]] = b[1];
    ++submissions;
    return 0;
}
extern "C" void release(void *p) { assert(p == buffer); }
static void sm8750_cpu_input_boost() {}
static void sm8750_gpu_input_boost() {}
static uint64_t nowMs() { return 1; }
static uint8_t inputImage[imageSize];
struct IOBufferMemoryDescriptor { const void *getBytesNoCopy() { return inputImage; } };
#define OSSafeReleaseNULL(p) do { assert(!(p)); (p) = nullptr; } while (false)
struct OSObject {};
struct IOTimerEventSource {
    unsigned delay = 0;
    void setTimeoutMS(unsigned ms) { delay = ms; }
};

struct ErhaiTouchHID : OSObject {
    unsigned burst = 0, stopAfter = 0, sleepAfter = 0;
    uint32_t stopping = 0, injectPending = 0;
    bool injectEnabled = false, fastDrainUsed = false;
    void waitWorker(volatile uint32_t *, uint32_t, uint32_t);
    static void pollTick(OSObject *, IOTimerEventSource *);
    uint8_t rapid[2][120]{};
    uint8_t wire[120]{}, penReport[10]{1}, penApplied = 1;
    uint32_t penWanted = 1, penAngle = 0;
    bool wide = false, penKnown = true, contactsDown = false, screen = true;
    bool recoveryPending = false, geniDmaActive = false, dmaSeClocked = false;
    bool readFault = false;
    uint8_t watchdogReports = 0;
    bool asleep = false, reloadOk = true, publishedAsleep = false;
    unsigned edges = 0, publishedWakes = 0, publishedReloads = 0, publishedSkips = 0;
    unsigned spiReadCount = 0, spiReadMaxUs = 0, spiReadTotalUs = 0, badChecksums = 0;
    unsigned penFrames = 0, penReleases = 0, penIdFrames = 0, penBadChecksums = 0;
    uint64_t dmaXferCount = 0, nativeDeferredStartMs = 0;
    void *pen = this;
    PatRotation rotation{};
    stylus::NtPen penCodec{};
    NativeRouter nativeRouter{};
    TouchWakeMachine wakeState{};
    struct {
        bool ok = true, armed = true, pending = false;
        unsigned clears = 0;
        bool afterEmpty = false, onArm = false, afterClear = false, enabled = true;
        void arm() {
            armed = true;
            if (onArm) { onArm = false; pending = true; }
        }
        void mask() { armed = false; }
        void clear() {
            assert(!armed);
            ++clears;
            pending = afterClear;
            afterClear = false;
        }
        bool latched() {
            const bool value = pending;
            if (!value && afterEmpty) { pending = true; afterEmpty = false; }
            return value;
        }
        bool live() { return enabled; }
    } irqPin;
    void setProperty(const char *, uint64_t, unsigned = 0) {}
    void nativeDeferred(uint64_t) {}
    bool applyPenScan(uint8_t) { assert(false); return false; }
    void ackPendingSleep() {}
    bool checkFirmwareAlive() { assert(false); return false; }
    IOBufferMemoryDescriptor image, *firmware = &image;
    IOBufferMemoryDescriptor *loadImage() { assert(false); return nullptr; }
    bool geniDmaEnsureReady() { return true; }
    bool loadController(IOBufferMemoryDescriptor *img) {
        assert(img == &image && !asleep && !stopping);
        return reloadOk;
    }
#include "Reload.inc"
    bool irqHwArmed() { return irqPin.armed; }
    bool shouldSleep() { return asleep; }
    bool parkDma() { dmaSeClocked = false; return true; }
    void fallbackToBitbang(const char *) { dmaSeClocked = geniDmaActive = false; }
    int requestRotation(uint64_t angle) { return angle ? -1 : 0; }
#include "ReadTouchFrame.inc"
    void read(uint32_t address, uint8_t *out, unsigned n) {
        assert(address == 0x130900 && n == (penApplied ? 120u : 65u));
        assert(!irqPin.armed && irqPin.clears >= edges);
        if (readFault) {
            assert(geniDmaActive);
            fallbackToBitbang("read"); // wire now represents the GPIO reread
        }
        memcpy(out, wire, n);
        if (stopAfter == edges) stopping = 1;
        if (sleepAfter == edges) asleep = true;
        // One edge arrives after the previous latch clear and SPI read.
        // The pin is one bit, never a count of unread packets.
        if (burst && --burst) {
            assert(!irqPin.pending);
            memcpy(wire, rapid[burst & 1], sizeof(wire));
            irqPin.pending = true;
        }
    }
    void sendPen() { handle(pen, penReport, 0, 0); }
    unsigned hidCount = 0;
    uint8_t lastHid[2][kScreenReportBytes]{};
    void deliverNative(const NativeOut &out) {
        for (unsigned i = 0; i < out.count; ++i)
            memcpy(lastHid[hidCount++ & 1], out.report[i], kScreenReportBytes);
    }
#include "ReleasePen.inc"
    void processContacts(const InjectPoint *, unsigned);
    void cancelAllTouches();
    void cancelContacts(bool);
    bool report();
    uint32_t serviceStep();
    void frame() { irqPin.pending = true; serviceStep(); }
};
#include "Route.inc"
#include "Worker.inc"

static void checksum(uint8_t *p, unsigned n) {
    p[n-1] = 0;
    for (unsigned i = 0; i+1 < n; ++i) p[n-1] -= p[i];
}
enum Event { Down = 1, Move = 2, Up = 3 };
static void finger(ErhaiTouchHID &d, unsigned id = 1, Event event = Down, unsigned slot = 0,
                   unsigned x = 1903-1170) {
    // Visible key at (1040,1170) after 270-degree rotation.
    const unsigned y = 1040;
    assert(slot < 10);
    uint8_t *p = d.wire + slot * 6;
    p[0] = uint8_t((id << 3) | event);
    if (d.wide) {
        p[1] = (x * 10) >> 8;
        p[2] = uint8_t(x * 10);
        p[3] = (y * 10) >> 8;
        p[4] = uint8_t(y * 10);
    } else {
        p[1] = x >> 4;
        p[2] = y >> 4;
        p[3] = uint8_t((x << 4) | (y & 15));
    }
    checksum(d.wire, 65);
}
#include "test_irq.inc"

static void lostLift(ErhaiTouchHID &d) {
    finger(d, 1, Up);
    d.wire[64] ^= 1;
    d.frame();
    assert(!d.contactsDown && !pointer.pressed && nativeIdle(d.nativeRouter));
    assert(router.blocked & 2);
}
static void reuseAfterLoss() {
    ErhaiTouchHID d;
    const auto rect = y7pack({380,476,1140,714});
    for (int format = 0; format < 2; ++format) for (int mode = 0; mode <= 8; ++mode) {
        d.penWanted = d.penApplied = mode & 1; // 65 and 120 byte reads
        d.wide = format;
        assert(!y7_configure(&d, panelRequest(rect, 1, mode)));
        finger(d);
        d.frame();
        finger(d, 1, Move);
        d.frame();
        lostLift(d);
        d.frame(); // consecutive failures cannot erase the lost edge
        const auto previous = d.nativeRouter;
        const unsigned sent = submissions;
        finger(d, 1, Down);
        d.frame();
        assert(!router.blocked && router.seen == 2);
        if (mode == 8) {
            assert(d.contactsDown && d.nativeRouter.downs == previous.downs + 1);
            assert(!pointer.pressed && sent == submissions);
        } else {
            assert(!d.contactsDown && pointer.pressed && router.owner == 1);
            assert(sent + 2 == submissions);
        }
        // Duplicate DOWN in a good stream must neither restart nor retap.
        d.frame();
        assert(d.nativeRouter.downs == previous.downs + (mode == 8));
        assert(submissions == sent + (mode == 8 ? 0 : 2));
        finger(d, 1, Up);
        d.frame();
        assert(!router.seen && !pointer.pressed && nativeIdle(d.nativeRouter));
    }
}
static void heldAfterLoss(bool wide) {
    ErhaiTouchHID d;
    d.wide = wide;
    const auto keys = panelRequest(y7pack({380,476,1140,714}), 1, 1);
    assert(!y7_configure(&d, keys));
    for (unsigned variant = 0; variant < 4; ++variant) {
        finger(d);
        d.frame();
        if (variant) {
            finger(d, 1, Move);
            d.frame();
        }
        lostLift(d);
        const unsigned count = submissions;
        // Repeated DOWN, continuation MOVE, two conflicting slots in either order.
        finger(d, 1, variant == 1 || variant == 2 ? Move : Down);
        if (variant >= 2) finger(d, 1, variant == 2 ? Down : Move, 9);
        d.frame();
        assert(!pointer.pressed && !d.contactsDown && router.blocked == 2);
        memset(d.wire, 0, sizeof(d.wire));
        for (int i = 0; i < 16; ++i) {
            finger(d, 1, i % 2 ? Move : Down);
            d.frame();
        }
        assert(count == submissions && !d.contactsDown);
        finger(d, 10, Down, 9); // the held ID cannot steal ownership
        d.frame();
        assert(pointer.pressed && router.owner == 10 && router.blocked == 2);
        finger(d, 1, Up);
        finger(d, 10, Move, 9);
        d.frame();
        assert(!router.blocked && router.owner == 10);
        finger(d, 1, Down); // reuse after a confirmed UP, no empty frame
        finger(d, 10, Up, 9);
        d.frame();
        assert(router.owner == 1 && pointer.pressed && !d.contactsDown);
        memset(d.wire, 0, sizeof(d.wire));
        d.frame();
        assert(!pointer.pressed && !router.seen);
    }
    // Reopen only the previous moving ID, regardless of hardware slot.
    finger(d);
    finger(d, 10, Down, 9);
    d.frame();
    finger(d, 10, Move, 9);
    d.frame();
    lostLift(d);
    finger(d, 10, Down);
    finger(d, 1, Down, 9);
    d.frame();
    assert(router.owner == 10 && router.blocked == 2 && !d.contactsDown);
    memset(d.wire, 0, sizeof(d.wire));
    d.frame();
    assert(!pointer.pressed && !router.seen);

    // A recovered key must re-evaluate current display orientation and
    // proximity. It cannot inherit its original keyboard route.
    for (unsigned i = 0; i < 9; ++i) {
        assert(!y7_configure(&d, keys));
        finger(d);
        d.frame();
        finger(d, 1, Move);
        d.frame();
        lostLift(d);
        if (i < 8) {
            const auto view = y7calibratedView({0,0,1920,1080,1080,int(i % 4) * 90,1}, 1 + i / 4, 1);
            assert(!y7_configure(&d, view));
        } else {
            auto *p = d.wire + 65;
            p[0] = 1; p[1] = 2; p[3] = 3; p[5] = 1;
            checksum(p, 14);
        }
        const auto before = d.nativeRouter;
        finger(d, 1, Down);
        d.frame();
        assert(!pointer.pressed && !router.owner && d.nativeRouter.downs == before.downs + 1);
        if (i == 8) assert(flags[1] == 0x11);
        memset(d.wire, 0, sizeof(d.wire));
        d.wire[65] = 0xff;
        d.frame();
        assert(!flags[1] && !router.seen && nativeIdle(d.nativeRouter));
        assert(!y7_configure(&d, Y7_VIEW_CLEAR));
    }
}
static void malformedAfterLoss(bool wide) {
    ErhaiTouchHID d;
    d.wide = wide;
    const auto keys = panelRequest(y7pack({380,476,1140,714}), 1, 1);
    for (unsigned variant = 0; variant < 10; ++variant) {
        const bool direct = variant & 1;
        assert(!y7_configure(&d, direct ? Y7_TAG : keys));
        finger(d);
        d.frame();
        finger(d, 1, Move);
        d.frame();
        lostLift(d);
        const auto before = d.nativeRouter;
        const unsigned sent = submissions;
        // Invalid activity is not a lift, even with a contradictory UP
        // before or after that slot. Keep another ID independently usable.
        const unsigned slot = variant >= 4 ? 9 : 0;
        memset(d.wire, 0, sizeof(d.wire));
        finger(d, 1, variant >= 6 ? Down : Move, slot);
        uint8_t *p = d.wire + 6 * slot;
        if (variant >= 8) p[0] = (1 << 3) | 4; // reserved event
        else if (variant & 2) p[wide ? 3 : 2] = 255;
        else p[1] = 255;
        if (variant >= 2) finger(d, 1, Up, 9 - slot);
        checksum(d.wire, 65);
        d.frame();
        assert(router.seen == 2 && router.blocked == 2);
        memset(d.wire, 0, sizeof(d.wire));
        finger(d, 1, Move);
        d.frame();
        assert(!pointer.pressed && !d.contactsDown && submissions == sent);
        assert(d.nativeRouter.downs == before.downs && router.blocked == 2);
        d.wire[1] = 255; // same invalid ID alongside a legitimate new ID
        finger(d, 10, Down, 1);
        d.frame();
        assert(router.blocked == 2 && (direct ? d.contactsDown : router.owner == 10));
        finger(d, 1, Up);
        finger(d, 10, Up, 1);
        d.frame();
        assert(!router.seen && !router.blocked && !d.contactsDown && !pointer.pressed);
        finger(d);
        d.frame();
        assert(direct ? d.contactsDown : router.owner == 1);
        memset(d.wire, 0, sizeof(d.wire));
        d.frame();
    }
}
static void turnover(bool wide, bool mirror) {
    ErhaiTouchHID d;
    d.wide = wide;
    const auto view = y7calibratedView({0,0,1920,1080,1080,270,1}, 1, 1);
    assert(!y7_configure(&d, mirror ? view : Y7_VIEW_CLEAR));
    assert(!y7_configure(&d, Y7_TAG));
    for (unsigned id = 1; id <= 8; ++id) finger(d, id, Down, id-1, id*100);
    d.frame();
    assert(d.nativeRouter.downs == 8 && d.hidCount == 1);
    for (unsigned i = 0; i < 32; ++i) {
        const unsigned old = i & 1 ? 9 : 1, next = i & 1 ? 1 : 9;
        for (unsigned id = 2; id <= 8; ++id) finger(d, id, Move, id-1, id*100);
        finger(d, old, Up, 0);
        finger(d, next, Down, 8, next*100);
        const unsigned reports = d.hidCount;
        d.frame();
        assert(d.nativeRouter.downs == 9 + i && d.nativeRouter.ups == 1 + i);
        assert(d.hidCount == reports + 2 && !d.nativeRouter.full);
        const auto *up = d.lastHid[reports & 1], *down = d.lastHid[(reports + 1) & 1];
        assert(up[1] == kSlotValid && (down[1] & kSlotTip) && up[2] == down[2]);
        assert(d.nativeRouter.slot[0].track == next && memcmp(up+3, down+3, 4));
        for (unsigned j = 1; j < 8; ++j) {
            const unsigned k = j * kScreenSlotBytes;
            assert((up[k+1] & kSlotTip) && !memcmp(up+k+1, down+k+1, kScreenSlotBytes));
        }
    }
    // True nine-finger overlap cannot be represented by the eight-slot HID.
    finger(d, 10, Down, 9);
    const auto before = d.nativeRouter;
    d.frame();
    assert(d.nativeRouter.full == before.full + 1 && d.nativeRouter.downs == before.downs);
    assert(d.nativeRouter.reports == before.reports + 1 && d.nativeRouter.maxFingers == 8);
    memset(d.wire, 0, sizeof(d.wire));
    d.frame();
    assert(nativeIdle(d.nativeRouter) && d.nativeRouter.downs == d.nativeRouter.ups);
    assert(!y7_configure(&d, Y7_VIEW_CLEAR));
}
static void consecutiveLoss(bool wide, bool keys) {
    ErhaiTouchHID d;
    d.wide = wide;
    assert(!y7_configure(&d, panelRequest(y7pack({380,476,1140,714}), 1, keys ? 0 : 8)));
    finger(d);
    d.frame();
    for (unsigned i = 0; i < 8; ++i) {
        lostLift(d);
        finger(d, 1, Down);
        d.frame();
        assert(!d.contactsDown && !pointer.pressed && router.blocked == 2);
    }
    finger(d, 1, Move);
    d.frame();
    assert(!d.contactsDown && !pointer.pressed);
    lostLift(d);
    finger(d, 1, Down);
    d.frame();
    assert(keys ? pointer.pressed : d.contactsDown);
    finger(d, 1, Up);
    d.frame();
    assert(!d.contactsDown && !pointer.pressed && !router.seen);
}
static void viewportLoss(bool wide) {
    ErhaiTouchHID d;
    d.wide = wide;
    assert(!y7_configure(&d, Y7_TAG));
    finger(d);
    d.frame();
    const auto view = y7calibratedView({0,0,1920,1080,1080,270,1}, 1, 1);
    assert(!y7_configure(&d, view));
    finger(d, 1, Move);
    d.frame();
    assert(d.nativeRouter.cancels == 1 && router.blocked == 2);
    for (unsigned i = 0; i < 2; ++i) {
        lostLift(d);
        finger(d, 1, Move);
        d.frame();
    }
    lostLift(d);
    finger(d, 1, Down);
    d.frame();
    assert(router.blocked == 2 && !d.contactsDown && !pointer.pressed);
    finger(d, 1, Up);
    d.frame();
    assert(!router.seen && !y7_configure(&d, Y7_VIEW_CLEAR));
}
static void rapidTaps(bool wide, bool scanPen) {
    constexpr unsigned taps = 64;
    for (int mode = 0; mode < 17; ++mode) {
        ErhaiTouchHID d;
        d.wide = wide;
        d.penWanted = d.penApplied = scanPen;
        const bool keyboard = mode < 8;
        assert(!y7_configure(&d, Y7_VIEW_CLEAR));
        assert(!y7_configure(&d, panelRequest(y7pack({380,476,1140,714}), 1, keyboard ? mode : 8)));
        if (mode > 8) {
            const int mirror = mode - 9;
            const auto view = y7calibratedView({0,0,1920,1080,1080,mirror % 4 * 90,1}, 1 + mirror / 4, 1);
            assert(!y7_configure(&d, view));
        }
        finger(d, 1, Up);
        memcpy(d.rapid[1], d.wire, sizeof(d.wire));
        finger(d, 1, Down);
        memcpy(d.rapid[0], d.wire, sizeof(d.wire));
        const unsigned downs = tipDowns, ups = tipUps;
        d.burst = 2 * taps;
        d.irqPin.pending = true;
        for (unsigned i = 0; i < 2 * taps; i += kMaxDrainFrames) {
            const auto wait = d.serviceStep();
            assert(d.edges == i + kMaxDrainFrames && d.edges == d.spiReadCount);
            assert(d.irqPin.armed == !d.burst && d.irqPin.pending == bool(d.burst));
            assert(wait == (d.burst ? kDrainYieldMs : kActiveIdleWaitMs));
            assert(!pointer.pressed && nativeIdle(d.nativeRouter) && !router.seen);
        }
        assert(d.nativeRouter.downs == (keyboard ? 0 : taps));
        assert(d.nativeRouter.ups == d.nativeRouter.downs && !d.nativeRouter.cancels);
        assert(tipDowns - downs == (keyboard ? taps : 0) && tipUps - ups == tipDowns - downs);
        // If both edges shared one latch and only the last packet is
        // readable, an UP cannot prove that a tap happened.
        const unsigned reports = submissions, hid = d.hidCount;
        finger(d, 1, Down);
        d.irqPin.pending = true;
        finger(d, 1, Up);
        d.irqPin.pending = true;
        d.serviceStep();
        d.serviceStep();
        assert(d.edges == 2 * taps + 1 && reports == submissions && hid == d.hidCount);
        assert(!y7_configure(&d, Y7_VIEW_CLEAR));
    }
}
static void watchdog(bool scanPen) {
    ErhaiTouchHID d;
    d.penWanted = d.penApplied = scanPen;
    assert(!y7_configure(&d, Y7_TAG));
    auto marker = [&](unsigned i, bool valid = false) {
        memset(d.wire, 0, sizeof(d.wire));
        for (unsigned j = 0; j < 6; ++j)
            d.wire[j] = i == 0 ? 0xfd : i == 1 ? 0xfe : (j & 1) ? 0xfd : 0xfe;
        if (valid) checksum(d.wire, 65);
    };
    auto three = [&](bool valid = false) {
        for (unsigned i = 0; i < 3; ++i) {
            marker(i, valid);
            d.frame();
            assert(!d.recoveryPending && d.irqPin.armed);
        }
    };
    finger(d);
    d.frame();
    three();
    assert(d.nativeRouter.cancels == 1 && d.badChecksums == 3 && router.blocked == 2);
    d.irqPin.pending = true;
    assert(d.serviceStep() == kDrainYieldMs && d.recoveryPending && !d.irqPin.armed);
    assert(d.wakeState.forceReload && !d.wakeState.reloads && d.badChecksums == 3);
    assert(!router.seen && !router.blocked && !pointer.pressed && d.nativeRouter.cancels == 1);
    d.reloadOk = false;
    assert(d.serviceStep() == kAwakeCheckMs && d.wakeState.reloadFailures == 1);
    d.reloadOk = true;
    assert(d.serviceStep() == kActiveIdleWaitMs && d.wakeState.reloads == 1);
    assert(!d.recoveryPending && d.irqPin.armed && d.edges == 5);

    // Every position matters, even in a nonmatching frame with a bad checksum.
    for (unsigned j = 0; j < 6; ++j) {
        three();
        d.wire[j] = 0xfc;
        d.frame();
        assert(!d.recoveryPending);
    }
    three();
    memset(d.wire, 0, sizeof(d.wire));
    d.frame();
    three();
    const auto edges = d.edges;
    d.asleep = true;
    assert(d.serviceStep() == kAsleepWaitMs && !d.irqPin.armed);
    d.asleep = false;
    assert(d.serviceStep() == kActiveIdleWaitMs && d.edges == edges && d.wakeState.reloads == 2);
    three();
    memset(d.wire, 0x77, 6);
    d.frame();
    assert(d.recoveryPending && d.serviceStep() == kActiveIdleWaitMs && d.wakeState.reloads == 3);

    // A failed DMA read may return an apparently good GPIO frame. Discard it.
    d.geniDmaActive = d.dmaSeClocked = true;
    three(true);
    const auto reads = d.spiReadCount;
    d.readFault = true;
    finger(d);
    d.frame();
    assert(d.recoveryPending && !d.geniDmaActive && d.spiReadCount == reads && d.nativeRouter.downs == 1);
    d.readFault = false;
    assert(d.serviceStep() == kActiveIdleWaitMs && d.wakeState.reloads == 4);
    three();
    memset(d.wire, 0, sizeof(d.wire));
    d.frame();

    // DMA checksum faults still fall back on the first bad frame, even on marker four.
    for (bool fourth : {false, true}) {
        d.geniDmaActive = d.dmaSeClocked = true;
        if (fourth) three(true);
        const auto bad = d.badChecksums;
        marker(0);
        d.frame();
        assert(!d.geniDmaActive && d.recoveryPending && d.badChecksums == bad + 1);
        assert(d.serviceStep() == kActiveIdleWaitMs);
    }
    // A valid checksum cannot hide a watchdog reset or dispatch frame four.
    d.geniDmaActive = d.dmaSeClocked = true;
    three(true);
    finger(d, 2, Down, 1);
    d.frame();
    assert(d.geniDmaActive && d.recoveryPending && d.nativeRouter.downs == 1);
    assert(d.serviceStep() == kActiveIdleWaitMs && d.wakeState.reloads == 7);
}

static void polledWatchdog() {
    for (unsigned value : {0xfdu, 0xfeu}) {
        ErhaiTouchHID d;
        d.irqPin.ok = d.irqPin.enabled = d.irqPin.armed = false;
        d.penWanted = d.penApplied = value == 0xfe;
        IOTimerEventSource timer;
        memset(d.wire, value, sizeof(d.wire));
        memset(d.rapid, value, sizeof(d.rapid));
        d.irqPin.pending = true;
        d.burst = 4;
        d.pollTick(&d, &timer);
        assert(d.edges == 4 && d.recoveryPending && timer.delay == kDrainYieldMs);
        d.reloadOk = false;
        d.pollTick(&d, &timer);
        assert(timer.delay == kAwakeCheckMs && d.wakeState.reloadFailures == 1 && d.edges == 4);
        d.reloadOk = true;
        d.pollTick(&d, &timer);
        assert(!d.recoveryPending && d.wakeState.reloads == 1 && timer.delay == kDrainYieldMs);
        timer.delay = 0;
        d.asleep = d.irqPin.pending = true;
        d.pollTick(&d, &timer);
        assert(!timer.delay && d.edges == 4 && d.wakeState.asleep());
    }
}

static void penGap() {
    for (unsigned end = 0; end < 4; ++end) {
        ErhaiTouchHID d;
        d.wide = end & 1;
        assert(!y7_configure(&d, panelRequest(y7pack({380,476,1140,714}), 1, 4)));
        finger(d);
        auto *p = d.wire + 65;
        p[0] = 1; p[1] = 2; p[3] = 3; p[5] = 1; p[7] = 6;
        checksum(p, 14);
        d.frame();
        assert(flags[1] == 0x11 && d.contactsDown && !pointer.pressed);
        const auto sent = submissions;
        const auto downs = tipDowns, ups = tipUps;
        // No edge, a missing pen sample, an ID frame and a damaged lift.
        assert(d.serviceStep() == kActiveIdleWaitMs && d.spiReadCount == 1);
        finger(d, 1, Move);
        p[0] = 0;
        d.frame();
        p[0] = 0xf0;
        d.frame();
        p[0] = 1; p[5] = 0;
        checksum(p, 14);
        p[13] ^= 1;
        d.frame();
        assert(d.penBadChecksums == 1 && d.penIdFrames == 1 && d.penFrames == 1);
        assert(submissions == sent && flags[1] == 0x11 && !pointer.pressed && d.contactsDown);
        if (end == 0) {
            finger(d, 1, Up);
            p[13] ^= 1;
            d.frame();
            d.frame();
            assert(d.penReleases == 1 && d.nativeRouter.ups == 1);
        } else if (end == 1) {
            d.wire[64] ^= 1;
            d.frame();
            d.frame();
            assert(d.badChecksums == 2 && d.nativeRouter.cancels == 1 && router.blocked == 2);
            d.cancelAllTouches();
        } else if (end == 2) {
            d.asleep = true;
            assert(d.serviceStep() == kAsleepWaitMs && d.serviceStep() == kAsleepWaitMs);
            assert(d.nativeRouter.cancels == 1 && d.spiReadCount == 4);
        } else {
            // The final marker contains a valid finger and pen. Neither may be delivered.
            memset(d.wire, 0xfd, 6);
            for (unsigned i = 0; i < 4; ++i) {
                finger(d, 1, Move, 1);
                if (i == 3) { p[5] = 1; checksum(p, 14); }
                d.frame();
            }
            assert(d.recoveryPending && d.nativeRouter.cancels == 1 && d.penFrames == 1);
        }
        assert(!d.contactsDown && nativeIdle(d.nativeRouter) && !router.seen && !pointer.pressed);
        assert(!flags[1] && !flags[2] && submissions == sent + 1 && tipDowns == downs && tipUps == ups + 1);
        for (unsigned j : {1u, 6u, 7u, 8u, 9u}) assert(!d.penReport[j]);
    }
}

int main() {
    fixture::make(inputImage, false);
    irqTests();
    watchdog(false);
    watchdog(true);
    polledWatchdog();
    penGap();
    puts("PASS NT36536 watchdog, IRQ/poll, GPIO/DMA recovery and mixed pen/contact gaps");
    for (unsigned i = 0; i < 4; ++i) {
        rapidTaps(i & 1, i & 2);
        turnover(i & 1, i & 2);
        consecutiveLoss(i & 1, i & 2);
    }
    puts("PASS 4352 rapid taps, single-bit IRQ coalescing, HID slot turnover and consecutive bad releases");
    viewportLoss(false);
    viewportLoss(true);
    malformedAfterLoss(false);
    malformedAfterLoss(true);
    reuseAfterLoss();
    heldAfterLoss(false);
    heldAfterLoss(true);
    puts("PASS touch edges: 12/16-bit ID reuse, invalid coordinates and conflicting IDs, UP, keyboard, mirror and pen");
    ErhaiTouchHID d;
    const auto rect = y7pack({380,476,1140,714});
    for (int format = 0; format < 2; ++format) for (int mode = 0; mode < 8; ++mode) {
        d.wide = format;
        assert(!y7_configure(&d, panelRequest(rect, 1, mode)));
        finger(d);
        d.frame();
        assert(pointer.pressed && !d.contactsDown);
        auto *p = d.wire + 65;
        p[0] = 1; p[1] = 2; p[3] = 3; p[5] = 1;
        checksum(p, 14);
        d.frame();
        assert(d.penReport[1] == 0x11 && !pointer.pressed && !flags[2]);
        assert(flags[1] == d.penReport[1]);
        const unsigned count = submissions;
        p[13] ^= 1; // bad pen-only checksum must not interrupt an active stroke
        d.frame();
        assert(count == submissions && flags[1] == 0x11);
        p[0] = 0xff;
        d.frame();
        assert(!flags[1] && !pointer.pressed && !d.contactsDown);
        memset(d.wire, 0, sizeof(d.wire));
        d.frame();
    }
    finger(d);
    d.frame();
    assert(pointer.pressed);
    memset(d.wire, 0, sizeof(d.wire));
    d.wire[64] = 1; // corrupt the final lift, with no further interrupt
    d.frame();
    assert(!pointer.pressed && !flags[1] && !flags[2]);
    const auto released = submissions;
    d.frame(); // a second corrupt frame cannot erase the cancellation barrier
    finger(d, 1, Move);
    d.frame(); // continuation of the same ID cannot become a second tap
    assert(submissions == released && !d.contactsDown && router.blocked == 2);
    finger(d, 2);
    d.frame(); // a genuinely new ID can still press a key
    assert(pointer.pressed && !router.blocked);
    memset(d.wire, 0, sizeof(d.wire));
    d.frame();
    assert(!pointer.pressed && !router.seen);

    for (int mode = 1; mode <= 2; ++mode) for (int angle = 0; angle < 360; angle += 90) {
        const auto view = y7calibratedView({0,0,1920,1080,1080,angle,1}, mode, 1);
        assert(!y7_configure(&d, view));
        finger(d);
        d.frame();
        assert(d.contactsDown && !pointer.pressed);
        const auto before = d.nativeRouter;
        d.wire[64] ^= 1;
        d.frame();
        assert(d.nativeRouter.cancels == before.cancels + 1 && d.nativeRouter.ups == before.ups);
        assert(nativeIdle(d.nativeRouter) && !d.contactsDown);
        assert(!y7_configure(&d, Y7_VIEW_CLEAR));
        assert(!y7_configure(&d, panelRequest(rect, 1, mode)));
        finger(d, 1, Move);
        d.frame();
        assert(!pointer.pressed && !d.contactsDown);
        memset(d.wire, 0, sizeof(d.wire));
        d.frame();
        assert(!router.blocked && !router.seen);
    }

    auto *pen = d.wire + 65;
    pen[0] = 1; pen[1] = 2; pen[3] = 3; pen[5] = 1;
    checksum(pen, 14);
    d.frame();
    assert(flags[1] == 0x11);
    pen[0] = 0xff;
    d.wire[64] = 1;
    d.frame();
    assert(!flags[1] && !d.penReport[1]);
    memset(d.wire, 0, sizeof(d.wire));

    // Interleave recovery markers and DMA checksum faults with repeated
    // sleep acknowledgements, a failed wake, then another sleep and wake.
    for (int iteration = 0; iteration < 32; ++iteration) {
        const auto before = d.wakeState;
        d.geniDmaActive = d.dmaSeClocked = true;
        d.wide = iteration & 2;
        finger(d);
        d.frame();
        assert(pointer.pressed);
        if (iteration & 1) d.wire[64] ^= 1;
        else memset(d.wire, 0x77, 6);
        d.frame();
        assert(d.recoveryPending && !d.irqPin.armed && !pointer.pressed);
        assert(!flags[1] && !flags[2] && !router.seen && nativeIdle(d.nativeRouter));
        d.asleep = true;
        d.serviceStep();
        d.serviceStep();
        assert(d.wakeState.asleep() && !d.dmaSeClocked);
        d.asleep = d.reloadOk = false;
        assert(d.serviceStep() == kAwakeCheckMs && d.recoveryPending);
        d.asleep = true;
        d.serviceStep();
        d.asleep = false;
        d.reloadOk = true;
        d.serviceStep();
        assert(!d.recoveryPending && !d.wakeState.asleep() && d.irqPin.armed);
        assert(d.wakeState.wakes == before.wakes + 2 && d.wakeState.sleeps == before.sleeps + 2);
        assert(d.wakeState.reloadFailures == before.reloadFailures + 1);
        assert(d.wakeState.reloads == before.reloads + 1);
        memset(d.wire, 0, sizeof(d.wire));
        d.frame();
    }
    puts("PASS touch worker: physical pen handoff, lost lifts, mirror and 32 recovery/sleep cycles");
}
