// SPDX-License-Identifier: LicenseRef-MITNC-1.0
// Exercise the staged kernel readout with a real request ABI and mock IOKit objects.
#include "Shot.h"
#include "Sm8750DpuFlipClient.h"
#include <cassert>
#include <cerrno>
#include <cstdio>
using IOReturn = int;
enum { kIOReturnSuccess, kIOReturnNotReadable, kIOReturnNotFound, kIOReturnBadArgument };
enum { kernel_task, kIOMapAnywhere, kIOMapReadOnly };
struct IOLock { bool held = false; } guard;
static IOLock *gLock = &guard;
static void IOLockLock(IOLock *p) { assert(!p->held); p->held = true; }
static void IOLockUnlock(IOLock *p) { assert(p->held); p->held = false; }
static bool gPanelPaused, allowUse=true, mapOK=true, flipDuringRead, failRead;
static bool pauseDuringRead, pendingDuringRead;
class OSObject { public: int uses = 0; } surface;
class IOMemoryMap {
public:
    int held = 0;
    void release() { assert(!guard.held && held == 1); --held; }
} mapped;
struct Memory {
    uint64_t getLength() { return 4096 + y700shot::payload; }
    IOMemoryMap *createMappingInTask(int, int, int flags) {
        assert(!guard.held && (flags & kIOMapReadOnly) && surface.uses == 1);
        if (!mapOK) return nullptr;
        ++mapped.held;
        return &mapped;
    }
} memory;
struct Cookie { OSObject *surface; Memory *memory; unsigned references; } window{&surface,&memory,1};
struct Hardware {
    bool dpUse(OSObject *s, Memory *m) {
        assert(guard.held && s==&surface && m==&memory);
        if (!allowUse) return false;
        ++s->uses;
        return true;
    }
    void dpUnuse(OSObject *s) { assert(!guard.held && s->uses==1); --s->uses; }
    void surfaceRelease(Cookie *c) {
        assert(c && !guard.held && !surface.uses && !mapped.held && c->references==2);
        --c->references;
    }
} gHw;
namespace smmu {
constexpr unsigned kSlots=1;
constexpr uint32_t slotIova(unsigned n) { assert(!n); return 0x89000000; }
}
namespace flip {
enum class State { ready, off };
struct Target {
    bool surface;
    uint32_t base, stride, flags, flagsStride, sourceWidth, sourceHeight, sourceX, sourceY;
    bool operator==(const Target &) const = default;
};
static bool sameTarget(const Target &a,const Target &b) { return a==b; }
}
struct Engine {
    flip::State state = flip::State::ready;
    struct { int shown=0, pending=-1; struct { void *cookie; } slot[1]{{&window}}; } slots;
    struct { unsigned flips, reshows, toBoot; } st{};
    flip::Target current{true,0x89001000+y700shot::meta,7680,0x89001000,128,1904,3040,0,0};
} gFlipper;
#include "ScanoutRead.inc"

static unsigned calls;
static int readFrame(void *, const OSObject *s, IOMemoryMap *map, uint64_t offset, uint32_t stride,
                     uint32_t w, uint32_t h) {
    assert(!guard.held && window.references==2 && s==&surface && s->uses==1);
    assert(offset==4096 && stride==(y700shot::tagged|7680) && w==1904 && h==3040);
    assert(map==(mapOK ? &mapped : nullptr));
    ++calls;
    if (flipDuringRead) ++gFlipper.st.flips;
    if (pauseDuringRead) gPanelPaused = true;
    if (pendingDuringRead) gFlipper.slots.pending = 0;
    return !map || failRead ? EFAULT : 0;
}
int main() {
    Sm8750DpuScanoutRequest r{readFrame,nullptr,0,false};
    auto run = [&] {
        Sm8750DpuScanoutDiagnostics d{};
        auto status = scanoutRead(&r,&d);
        assert(!guard.held && window.references==1 && !surface.uses && !mapped.held);
        assert(r.changed==(d.busy==Sm8750DpuScanoutBusy::changed));
        return status;
    };
    gPanelPaused=true;
    assert(run()==kIOReturnNotReadable);
    gPanelPaused=false;
    // The diagnostic ABI exports native UBWC only. Never describe a
    // reduced canvas as the larger, native-size metadata/pixel pair.
    const auto original = gFlipper.current;
    gFlipper.current.sourceWidth = 1524;
    gFlipper.current.sourceHeight = 2432;
    gFlipper.current.stride = 6144;
    gFlipper.current.base = gFlipper.current.flags + 77824;
    assert(run()==kIOReturnNotReadable && !calls);
    gFlipper.current = original;
    allowUse=false;
    assert(run()==kIOReturnNotReadable);
    allowUse=true;
    gFlipper.slots.pending=0;
    assert(run()==kIOReturnNotReadable);
    gFlipper.slots.pending=-1;
    gFlipper.slots.shown=-1;
    assert(run()==kIOReturnNotReadable && !calls);
    gFlipper.slots.shown=0;
    mapOK=false;
    assert(!run() && r.error==EFAULT);
    mapOK=true;
    failRead=true;
    assert(!run() && r.error==EFAULT);
    failRead=false;
    assert(!run() && !r.error && !r.changed);
    flipDuringRead=true;
    assert(!run() && !r.error && r.changed && calls==4);
    flipDuringRead=false;
    pendingDuringRead=true;
    assert(!run() && !r.error && r.changed && calls==5);
    pendingDuringRead=false;
    gFlipper.slots.pending=-1;
    pauseDuringRead=true;
    assert(!run() && !r.error && r.changed && calls==6);
    puts("PASS held readout, pending flip, failed mapping, copy error, frame change, no leaked references");
}
