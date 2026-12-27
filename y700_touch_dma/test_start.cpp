// SPDX-License-Identifier: BSD-2-Clause-Patent
// Run the staged HID portions of start(), releaseBus(), publishNative() and nativeDeferred().
#include <cassert>
#include <cstdio>
#include <cstring>
#include <initializer_list>
#include "ErhaiBoard.h"
#include "TouchNative.h"
using namespace erhai;
using namespace erhaitouch;

enum class Fault { none, report, penBuffer, image, lock, matching, notify, attach, start };
static Fault fault;
static unsigned live, attached, published, screens, observers, locks, parents;
static bool display;
static constexpr char uuidText[] = "4F4C4544-0000-4000-8000-000000000001";
static uint64_t nowMs() { return 123; }
static void IOLog(const char *, ...) {}
static bool panelDisplayUuid(char *out, size_t capacity) {
    assert(capacity >= sizeof(uuidText));
    if (display) memcpy(out, uuidText, sizeof(uuidText));
    return display;
}
static constexpr int kIODirectionNone = 0, gIOFirstPublishNotification = 1, kIOServiceSynchronous = 2;
#define OSSafeReleaseNULL(p) do { if (p) (p)->release(); (p) = nullptr; } while (false)
struct Object {
    Object() { ++live; }
    virtual ~Object() { --live; }
    void release() { delete this; }
};
struct IOBufferMemoryDescriptor : Object {
    size_t capacity;
    explicit IOBufferMemoryDescriptor(size_t n) : capacity(n) {}
    static IOBufferMemoryDescriptor *withCapacity(size_t n, int) {
        if (fault == (n == kScreenReportBytes ? Fault::report : Fault::penBuffer)) return nullptr;
        return new IOBufferMemoryDescriptor(n);
    }
    void setLength(size_t n) { assert(n == capacity); }
};
static IOBufferMemoryDescriptor *loadImage() {
    return fault == Fault::image ? nullptr : new IOBufferMemoryDescriptor(imageSize);
}
struct IOLock { bool held = false; };
static IOLock *IOLockAlloc() {
    if (fault == Fault::lock) return nullptr;
    ++locks;
    return new IOLock;
}
static void IOLockLock(IOLock *l) { assert(l && !l->held); l->held = true; }
static void IOLockUnlock(IOLock *l) { assert(l->held); l->held = false; }
static void IOLockFree(IOLock *l) { assert(!l->held && !observers); --locks; delete l; }
struct OSDictionary : Object {};
struct IONotifier {
    IONotifier() { ++observers; }
    void remove() { --observers; delete this; }
};
struct IOService {
    bool start(IOService *) { ++parents; return true; }
    void stop(IOService *) { assert(parents == 1); --parents; }
    static OSDictionary *serviceMatching(const char *name) {
        assert(!strcmp(name, "IOHIDEventService"));
        return fault == Fault::matching ? nullptr : new OSDictionary;
    }
    static IONotifier *addMatchingNotification(int kind, OSDictionary *, int, void *, void *) {
        assert(kind == gIOFirstPublishNotification && locks == 1);
        return fault == Fault::notify ? nullptr : new IONotifier;
    }
};
struct ErhaiStylusHID : Object {
    bool init() { return true; }
    bool attach(IOService *) { ++attached; return true; }
    void detach(IOService *) { --attached; }
    bool start(IOService *) { return true; }
    void registerService() { ++published; }
    void terminate(int) { --published; --attached; }
};
struct ErhaiTouchScreenHID : ErhaiStylusHID {
    bool attach(IOService *owner) { return fault != Fault::attach && ErhaiStylusHID::attach(owner); }
    bool start(IOService *) { return fault != Fault::start; }
    void registerService() { ++screens; ++published; }
    void setProperty(const char *, bool) {}
    void setProperty(const char *key, const char *text) {
        assert(!strcmp(key, "displayUUID") && !strcmp(text, uuidText));
    }
};
struct ErhaiTouchHID : IOService {
    IOBufferMemoryDescriptor *screenReportBuf = nullptr, *penReportBuf = nullptr, *firmware = nullptr;
    IOLock *screenLock = nullptr;
    IONotifier *eventPublished = nullptr;
    ErhaiStylusHID *pen = nullptr;
    ErhaiTouchScreenHID *screen = nullptr;
    NativeRouter nativeRouter{};
    uint8_t penReport[10]{};
    char nativeUuid[40]{};
    uint64_t nativeDeferredStartMs = 0, nativeDeferredTryMs = 0;
    static constexpr int eventServicePublished = 1;
    static void strlcpy(char *to, const char *from, size_t size) {
        assert(strlen(from) < size);
        memcpy(to, from, strlen(from) + 1);
    }
    void publishNativeProps() {}
    void cancelAllTouches() {}
    void releasePen() {}
    bool publishNative();
    void nativeDeferred(uint64_t);
    bool start(IOService *provider) {
#include "ScreenStart.inc"
        return true;
    }
    void releaseBus() {
#include "ScreenClose.inc"
    }
};
#include "ScreenPublish.inc"

static void clean() {
    assert(!live && !attached && !published && !observers && !locks && !parents);
}

int main() {
    IOService provider;
    display = true;
    for (auto f : {Fault::report, Fault::image, Fault::lock, Fault::matching, Fault::notify}) {
        fault = f;
        ErhaiTouchHID d;
        assert(!d.start(&provider) && !screens);
        clean();
    }
    {
        fault = Fault::none;
        ErhaiTouchHID d;
        assert(d.start(&provider) && screens == 1 && published == 2 && !d.nativeDeferredStartMs);
        d.releaseBus();
        d.stop(&provider);
        clean();
    }
    // Delayed UUID publication is not resource failure. Keep the original 500 ms cadence.
    for (auto f : {Fault::none, Fault::penBuffer, Fault::attach, Fault::start}) {
        fault = f;
        screens = 0;
        display = false;
        ErhaiTouchHID d;
        assert(d.start(&provider) && d.nativeDeferredStartMs && !d.screen && observers == 1);
        assert(d.screenReportBuf && (d.penReportBuf != nullptr) == (f != Fault::penBuffer));
        display = true;
        d.nativeDeferred(nowMs() + 499);
        assert(!d.screen);
        d.nativeDeferred(nowMs() + 500);
        const bool success = f != Fault::attach && f != Fault::start;
        assert(!d.nativeDeferredStartMs && bool(d.screen) == success && screens == unsigned(success));
        assert(attached == 1 + screens && published == attached);
        d.releaseBus();
        d.stop(&provider);
        clean();
    }
    puts("PASS staged touch startup, resource failures, late UUID and HID teardown");
}
