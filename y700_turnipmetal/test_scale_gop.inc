// SPDX-License-Identifier: LicenseRef-MITNC-1.0
// The same frame must survive the GOP wait, plan, V5 conversion and both
// VIGs. Model only the surface metadata, GPU reply and IOService dispatch.
#include "Frame.h"
#include "GopScale.h"
#include "GopFence.h"
#include "GopRefresh.h"

namespace panel_flow {
using namespace gopcompose;
struct IOSurface : FakeSurface {
    uint32_t w, h, pitch, compression, element = 4, edge = 1;
    IOSurface(uint64_t pa, uint32_t width, uint32_t height, uint32_t stride,
              uint32_t type = 0, uint64_t bytes = 0)
        : FakeSurface(pa, bytes ? bytes : uint64_t(stride)*height),
          w(width), h(height), pitch(stride), compression(type) {}
};
static auto ioSurfaceWidth(const IOSurface *s) { return s->w; }
static auto ioSurfaceHeight(const IOSurface *s) { return s->h; }
static auto ioSurfacePixelFormat(const IOSurface *s) { return s->compression ? kFormatBGRALossless : kFormatBGRA; }
static auto ioSurfacePlaneCount(const IOSurface *s) { return unsigned(s->compression != 0); }
static auto ioSurfaceBaseOffset(const IOSurface *) { return 0u; }
static auto ioSurfaceBytesPerRow(const IOSurface *s) { return s->pitch; }
static auto ioSurfacePlaneBytesPerRow(const IOSurface *s, int) { return s->pitch; }
static auto ioSurfacePlaneBytesPerElement(const IOSurface *s, int) { return s->element; }
static auto ioSurfacePlaneElementWidth(const IOSurface *s, int) { return s->edge; }
static auto ioSurfacePlaneElementHeight(const IOSurface *s, int) { return s->edge; }
static auto ioSurfacePlaneWidth(const IOSurface *s, int) { return s->w; }
static auto ioSurfacePlaneHeight(const IOSurface *s, int) { return s->h; }
static auto ioSurfacePlaneOffset(const IOSurface *, int) { return 0u; }
static auto ioSurfaceCompressionTypeOfPlane(const IOSurface *s, int) { return s->compression; }
static auto ioSurfaceAllocSize(const IOSurface *s) { return s->length; }
static auto ioSurfaceMemory(IOSurface *s) { return s; }
#include "Image.inc"

using IOReturn = int;
enum { kIOReturnSuccess, kIOReturnTimeout, kIOReturnNotReady, kIOReturnBusy };
static unsigned gFlipLossless = 1;
static uint64_t mach_absolute_time() { return 1; }
static void nanoseconds_to_absolutetime(uint64_t t, uint64_t *n) { *n=t; }
static void absolutetime_to_nanoseconds(uint64_t t, uint64_t *n) { *n=t; }
struct OSDictionary {};
struct IOService : Rig {
    static OSDictionary *serviceMatching(const char *) { return nullptr; }
    static IOService *copyMatchingService(OSDictionary *) { return nullptr; }
    bool timeout = false, paused = false, noReply = false, unavailable = false;
    const void *busy = nullptr;
    unsigned waits = 0, submissions = 0, keep = 0;
    uint64_t period = 6060606;
    int callPlatformFunction(int symbol, bool, void *arg, void *handoff, void *, void *) {
        if (symbol == 1) {
            ++waits;
            auto &frame = *static_cast<GpuFrame *>(arg);
            CHECK(frame.period == period && frame.wanted != 0);
            if (busy && (busy == frame.surfaces[0] || busy == frame.surfaces[1])) return kIOReturnBusy;
            return timeout ? kIOReturnTimeout : kIOReturnSuccess;
        }
        ++submissions;
        auto &request = *static_cast<Sm8750DpuFlipRequest *>(arg);
        if (unavailable) return kIOReturnNotReady;
        if (noReply) return kIOReturnSuccess;
        if (paused) { request.result = kSm8750DpuFlipPaused; return kIOReturnSuccess; }
        keep += request.keepBase;
        f.request(request, uintptr_t(handoff) == kSm8750DpuFlipProducerComplete);
        return kIOReturnSuccess;
    }
};
#define Y700_TURNIP_PANEL 1
#define OSSafeReleaseNULL(p) ((p) = nullptr)
#define GOPLOG(...) ((void)0)
template<class... Args> void trace(Args...) {}
#define erhaiTrace(ctx, event, ...) trace(__VA_ARGS__)
struct NativeGopDisplay {
    IOService device, *fDpu = &device;
    IOService *ensureGpu() { return &device; }
    int fGpuFrameSymbol = 1, fDpuFlipSymbol = 2;
    uint64_t fVsyncAbs = 0, fDpuLookupNext = 0, fCopyNs = 0, fGpuWaitNs = 0, fGpuWaitMaxNs = 0;
    unsigned fGpuWaits = 0, fGpuNotRetired = 0, fCopies = 0, fLosslessFlips = 0, fCursorJobs = 0;
    struct { unsigned v_width = 1904, v_height = 3040; } fVideo;
    unsigned fRefreshPolicy = kRefreshUncovered, fRefreshSkipped = 0, fUnfinishedJobs = 0, fUnfinishedTotal = 0;
    unsigned fNeedFence = 0, fDamageFullS = 0, fLastFullCompose = 0, fRefreshAborts = 0;
    unsigned fWholeNoRegion = 0, fWholeUncovered = 0, fWholePeriodic = 0, fWholeOther = 0, fDamageNothing = 0;
    unsigned fFlipCopies = 0, fCursorForced = 0, fCursorX = 0, fCursorY = 0;
    bool fNeedFenced = false, fAuditFailedNow = false;
    uint64_t fPresentedContent = 0, fPresented = 0, fLastLatchAbs = 0, fPresentedFlips = 0, fPresentedCopies = 0;
    uint64_t fCalibratedPeriodAbs = 0;
    IOSurface *fFlippedSurface = nullptr;
    IOSurface *lastCopy = nullptr;
    BaseGeometry fFlippedGeometry{};
    BaseGeometry copiedGeometry{};
    bool abortCopy = false, copiedFull = false;
    struct Event { void interruptOccurred(void *, void *, int) {} } *fJobDone = nullptr;
    unsigned fFlips = 0, fHardwareScaledFrames = 0, fHardwareScaleRefusals = 0;
    bool fLosslessLayoutLogged = false, fFrameCovered = false, fFlipMode = true, fHwCursor = true;
    bool fUnfinished = false, fDamageMode = true, fDamageAuditOff = false;
    PanelState fPanel{};
    gopfence::Outcome fLastFence{};
    uint64_t effectivePeriodAbs() { return device.period; }
    bool waitFrame(const Job &, uint32_t &);
    bool dpuFlip(IOSurface *, Sm8750DpuFlipRequest *, bool, const BaseGeometry *, bool, IOSurface *,
                 const Overlay *, const Rect *);
    void setProperty(const char *, unsigned, unsigned) {}
    void setFlippedSurface(IOSurface *s, BaseGeometry g) { fFlippedSurface=s; fFlippedGeometry=g; }
    void overlayOf(IOSurface *s,int x,int y,Overlay *o) {
        *o = {};
        if (s) *o = {true,x,y,panelRect(s->w,s->h),0,0};
    }
    void clearDroppedBase(const Job &j) { CHECK(j.base); }
    bool compose(const Plan &plan,const Job &job,IOSurface *s,IOSurface *,const Overlay &,const Rect &,bool *copied) {
        CHECK(y700Image(s).layout == y700frame::Layout::linear);
        *copied = false;
        if (abortCopy) return true;
        copiedGeometry = job.geometry;
        copiedFull = plan.full;
        lastCopy = s;
        *copied=true;
        ++fCopies;
        return false;
    }
    void runJob(const Job &,bool,bool,bool *);
    bool present(const Job &job) {
        uint32_t fence = 0;
        bool flipped = false;
        const bool ready = waitFrame(job, fence);
        runJob(job, ready, ready && (job.base || job.overlay), &flipped);
        return flipped;
    }
#include "PanelOwner.inc"
    bool y700_cursor_flip(void *, IOSurface *s, Sm8750DpuFlipRequest *r, bool ready,
                          const BaseGeometry *g, bool keep, IOSurface *c, const Overlay *o, const Rect *p) {
        return dpuFlip(s,r,ready,g,keep,c,o,p);
    }
};
#include "Wait.inc"
#include "PanelSend.inc"
#include "PanelRun.inc"
#undef erhaiTrace
#undef GOPLOG
#undef OSSafeReleaseNULL
#undef Y700_TURNIP_PANEL

static void retry(IOSurface &s) {
    NativeGopDisplay d;
    CHECK(d.device.ready());
    Pipeline pipe{};
    Slot slot{};
    Busy busy{};
    SwapLayers layers{};
    layers.mask=1;
    layers.surface[0]=&s;
    LayerChange change{};
    Job swap=pipe.swapJob(layers,false,0,true,&change), job{}, displaced{};
    pipe.pending=true;
    offer(slot,swap,&displaced);
    // Miss the first GPU deadline. Once the retry latches, exhaust the
    // original 30-tick countdown: no later refresh may expose the splash.
    for (int tick=0; tick<=31; ++tick) {
        if (tick) {
            if (pipe.refreshJob(&job)) offer(slot,job,&displaced);
            if (pipe.retryJob(d.fUnfinished,&job)) offer(slot,job,&displaced);
        }
        if (!takeJob(slot,busy,&job)) continue;
        d.device.timeout=!tick;
        uint32_t fence=0;
        bool flipped=false;
        const bool ready=d.waitFrame(job,fence);
        d.runJob(job,ready,ready && job.base,&flipped);
        uint64_t done=0;
        if (finishJob(busy,&done,pipe.pending ? swap.serial : 0)) pipe.swapDone(flipped);
        if (!tick) { CHECK(d.fUnfinished && !d.device.submissions); continue; }
        CHECK(!d.fUnfinished && d.fPanel.flipped && d.device.f.current.surface);
        CHECK(d.device.f.current.sourceWidth==1524 && d.device.f.current.sourceHeight==2432);
        CHECK(d.device.f.current.flagsStride==(y700Image(&s).tiled() ? 128u : 0u));
    }
    CHECK(d.device.submissions==1 && !d.device.f.st.toBoot && !d.fHardwareScaleRefusals);
    CHECK(d.fPresentedFlips==1 && d.fHardwareScaledFrames==1 && !d.fCopies && !d.fPresentedCopies);
    d.device.f.revert("end");
    CHECK(!d.device.hw.liveCookies);
}

static void rejectedTile(IOSurface &tile, bool crop) {
    IOSurface native(0x910000000ull,1904,3040,7616);
    NativeGopDisplay d;
    if (!crop) d.device.dpu.regs[kMdp+kPipes[1].base+0xa00]=0;
    CHECK(d.device.ready() && d.device.f.scaleReady==crop);
    Job j{};
    j.kind=Job::kFull;
    j.flip=true;
    j.base=&native;
    j.content=1;
    bool flipped=false;
    uint32_t fence=0;
    CHECK(d.waitFrame(j,fence));
    d.runJob(j,true,true,&flipped);
    CHECK(flipped && d.fFlippedSurface==&native && !d.fCopies);
    j.base=&tile;
    j.content=2;
    if (crop) j.geometry.source={0,0,1522,2432};
    const bool ready=d.waitFrame(j,fence);
    CHECK(ready!=crop);
    d.runJob(j,ready,ready,&flipped);
    CHECK(!flipped && d.fUnfinished && !d.fFlippedSurface && !d.device.f.current.surface);
    CHECK(d.lastCopy==&native && d.fCopies==1 && d.fPresented==1);
    j.refresh=j.last=true;
    j.flip=false;
    CHECK(!d.present(j) && !d.fUnfinished && !d.fBootPending && d.fCopies==1);
    d.device.f.revert("end");
    CHECK(!d.device.hw.liveCookies);
}

struct Sequence : NativeGopDisplay {
    Pipeline pipe{};
    Sequence() { CHECK(device.ready()); pipe.damage=true; }
    ~Sequence() {
        device.f.revert("end");
        CHECK(!device.hw.liveCookies);
    }
    Job swap(IOSurface *s, bool cursor=false, int x=0) {
        SwapLayers layers{};
        layers.mask=cursor ? 2 : 1;
        layers.surface[cursor ? 1 : 0]=s;
        layers.x1=x;
        layers.y1=400;
        LayerChange change{};
        return pipe.swapJob(layers,false,0,true,&change);
    }
    Job refresh() {
        Job j{};
        CHECK(pipe.forcedRefreshJob(&j));
        return j;
    }
    bool scanning(IOSurface &s) {
        const auto &f=device.f;
        return fPanel.flipped && fFlippedSurface==&s && f.slots.shown>=0 &&
            f.slots.slot[f.slots.shown].key==&s && f.current.surface && f.programmedValid &&
            f.current.sourceWidth==s.w && f.current.sourceHeight==s.h &&
            bool(f.current.flagsStride)==y700Image(&s).tiled();
    }
};

static void cursorRetry(IOSurface &base) {
    IOSurface glyph(0x930000000ull,64,64,256), next(0x940000000ull,64,64,256);
    Sequence d;
    d.device.busy=&base;
    CHECK(!d.present(d.swap(&base)) && d.fUnfinished);
    d.device.busy=nullptr;
    // A stream of layer-one swaps must not starve layer zero until a quiet VBL.
    CHECK(d.present(d.swap(&glyph,true,928)) && d.scanning(base) && !d.fUnfinished);
    CHECK(!d.device.keep && d.device.f.cursorCurrent.half[0].outX==928);
    CHECK(d.present(d.swap(&glyph,true,984)) && d.device.keep==1);
    CHECK(d.device.f.cursorCurrent.half[0].outX==984);
    const auto shown=d.fPresented;
    d.device.busy=&next;
    CHECK(!d.present(d.swap(&next,true,-10)) && d.fUnfinished);
    CHECK(d.scanning(base) && !d.device.f.cursorCurrent.visible() && d.device.f.cursorSlots.shown<0);
    CHECK(d.fPresented==shown && !d.fCopies && !d.device.f.st.toBoot);
    d.device.busy=nullptr;
    CHECK(d.present(d.refresh()) && d.scanning(base) && !d.fUnfinished);
    CHECK(d.device.f.cursorCurrent.half[0].srcX==10 && d.device.f.cursorCurrent.half[0].w==54);
    CHECK(d.present(d.swap(nullptr,true)) && !d.device.f.cursorCurrent.visible());
    const auto submissions=d.device.submissions;
    d.device.timeout=true;
    CHECK(!d.present(d.refresh()) && !d.fUnfinished);
    d.device.timeout=false;
    CHECK(!d.present(d.refresh()) && d.device.submissions==submissions && d.scanning(base));
    // A wake invalidates the DPU's clean and programmed epochs. Even if a
    // move wins the race with the wake refresh it must reprogram the base.
    d.device.f.invalidateCleanEpochs();
    d.fUnfinished=true;
    CHECK(d.present(d.swap(&glyph,true,1200)) && d.scanning(base));
    CHECK(d.device.f.cursorCurrent.half[0].outX==1200 && !d.fUnfinished);
    CHECK(!d.device.f.st.toBoot && !d.fCopies);
}

static void cursorRefusal(IOSurface &tile) {
    IOSurface glyph(0x930000000ull,64,64,256);
    Sequence d;
    CHECK(d.present(d.swap(&tile)));
    glyph.mapFails=true;
    CHECK(!d.present(d.swap(&glyph,true,100)) && d.fUnfinished && d.scanning(tile));
    CHECK(!d.present(d.refresh()) && d.fUnfinished && d.scanning(tile));
    CHECK(!d.device.f.st.toBoot && !d.fCopies && d.fPresented==1);
    glyph.mapFails=false;
    CHECK(d.present(d.refresh()) && !d.fUnfinished && d.device.f.cursorCurrent.visible());
    CHECK(d.scanning(tile) && d.fPresented==2);
}

static void combinedRefusal(IOSurface &tile, IOSurface &full, bool hwCursor) {
    IOSurface glyph(0x930000000ull,64,64,256);
    Sequence d;
    d.fHwCursor=hwCursor;
    CHECK(d.present(d.swap(&tile)));
    auto j=d.swap(&full);
    j=mergeJobs(j,d.swap(&glyph,true,952));
    glyph.mapFails=true;
    CHECK(!d.present(j) && d.scanning(full) && !d.device.f.cursorCurrent.visible());
    CHECK(d.fPresented==1 && d.fUnfinished && !d.device.f.st.toBoot && !d.fCopies);
    glyph.mapFails=false;
    CHECK(d.present(d.refresh())==hwCursor);
    CHECK(!d.fUnfinished && d.scanning(full) && d.device.f.cursorCurrent.visible()==hwCursor);
    CHECK(d.fPresented==(hwCursor ? 2u : 1u) && !d.device.f.st.toBoot && !d.fCopies);
}

static void transitions(IOSurface &zoom, IOSurface &tile, IOSurface &native, IOSurface &full) {
    Sequence d;
    for (unsigned hz : {60u,90u,120u,144u,165u}) {
        d.device.period=1000000000ull/hz;
        for (auto *s : {&zoom,&full,&tile,&native}) {
            d.device.hw.nextFrame=d.device.hw.nowUs()+1000000/hz;
            CHECK(d.present(d.swap(s)) && d.scanning(*s) && !d.fUnfinished);
        }
    }
    CHECK(!d.fCopies && !d.device.f.st.toBoot && d.fPresented==20 && d.fHardwareScaledFrames==10);
    CHECK(d.present(d.swap(&zoom)));
    // An unchanged V5 target is a reshow, not another latch.
    CHECK(d.present(d.swap(&zoom)) && d.fPresented==21 && d.fHardwareScaledFrames==11);
    d.device.f.invalidateCleanEpochs();
    d.fUnfinished=true;
    CHECK(d.present(d.refresh()) && d.scanning(zoom) && d.fPresented==21 && d.fHardwareScaledFrames==11);
}

static void preserve(IOSurface &zoom, IOSurface &full, bool reused) {
    Sequence d;
    CHECK(d.present(d.swap(&zoom)));
    full.mapFails=true;
    if (reused) d.device.busy=&zoom;
    CHECK(!d.present(d.swap(&full)) && !d.fPanel.flipped && d.fUnfinished);
    CHECK(d.device.waits==3 && d.fPresented==1 && d.fCopies==unsigned(!reused));
    if (!reused) {
        CHECK(d.lastCopy==&zoom && d.copiedFull && d.copiedGeometry.source==panelRect(1524,2432));
        CHECK(d.copiedGeometry.destination==panelRect(1904,3040));
    }
    full.mapFails=false;
    d.device.busy=nullptr;
    CHECK(d.present(d.refresh()) && d.scanning(full) && !d.fUnfinished);
}

static void lateRetry(IOSurface &zoom) {
    Sequence d;
    d.device.timeout=true;
    CHECK(!d.present(d.swap(&zoom)));
    d.device.timeout=false;
    d.device.dpu.latchNever=d.abortCopy=true;
    const auto retry=d.refresh();
    CHECK(!d.present(retry) && d.device.f.slots.pending>=0);
    CHECK(d.fBootPending && d.fUnfinished && !d.fPresented && !d.fCopies);
    d.device.dpu.latchNever=d.abortCopy=false;
    d.device.dpu.frame();
    Sm8750DpuFlipRequest boot{};
    CHECK(d.retireToBoot(retry,boot,false) && !d.fBootPending && d.device.f.slots.pending<0);
    CHECK(d.present(d.refresh()) && d.scanning(zoom) && d.fPresented==1);
}

static void failuresAndDamage(IOSurface &native, IOSurface &tile) {
    Sequence d;
    auto j=d.swap(&native);
    j.geometry.destination={100,0,1704,3040};
    CHECK(!d.present(j) && d.fPanel.current && d.fCopies==1);
    j=d.swap(&native);
    j.frameAll=false;
    native.mapFails=true;
    CHECK(!d.present(j) && d.copiedFull && d.fCopies==2 && d.fPresented==2);
    native.mapFails=false;
    CHECK(d.present(d.swap(&tile)));
    d.device.noReply=true;
    CHECK(!d.present(d.swap(&native)) && d.fBootPending && d.scanning(tile) && d.fPresented==3);
    d.device.noReply=false;
    Sm8750DpuFlipRequest boot{};
    CHECK(d.retireToBoot(j,boot,false));
    d.device.paused=true;
    CHECK(!d.present(d.refresh()) && d.fUnfinished && d.fPresented==3);
    d.device.paused=false;
    CHECK(d.present(d.refresh()) && d.scanning(native) && d.fPresented==4);
}

static void serviceFailure(IOSurface &zoom, IOSurface &native) {
    Sequence d;
    d.device.unavailable=true;
    CHECK(!d.present(d.swap(&zoom)) && !d.fBootPending && !d.fPresented && d.fUnfinished);
    d.device.unavailable=false;
    CHECK(d.present(d.refresh()) && d.scanning(zoom) && d.fPresented==1);
    d.device.unavailable=true;
    auto j=d.swap(&native);
    CHECK(!d.present(j) && d.fBootPending && d.scanning(zoom) && d.fPresented==1);
    d.device.unavailable=false;
    Sm8750DpuFlipRequest boot{};
    CHECK(d.retireToBoot(j,boot,false) && !d.fBootPending);
    CHECK(d.present(d.refresh()) && d.scanning(native) && d.fPresented==2);
}

static void badGeometry(IOSurface &tile) {
    Sequence d;
    for (auto roi : {Rect{1,0,1524,2432}, Rect{-1,0,1524,2432}, Rect{0,0,0,12}, Rect{0,0,1525,2432}}) {
        Job job=d.swap(&tile);
        job.geometry.source=roi;
        CHECK(!d.present(job));
        job.geometry.source={};
        job.geometry.destination=roi;
        CHECK(!d.present(job));
    }
    CHECK(!d.device.waits && !d.device.submissions && !d.fPresented && !d.fCopies);
}

static void exercise() {
    IOSurface padded(0x8d0000000ull,1524,2432,6144), tight(0x8e0000000ull,1524,2432,6096);
    IOSurface agx(0x8f0000000ull,1524,2432,6144,SurfaceCompressionAgx);
    IOSurface tile(0x900000000ull,1524,2432,6144,SurfaceCompressionAgx,15020032);
    IOSurface native(0x910000000ull,1904,3040,7616);
    IOSurface full(0x920000000ull,1904,3040,7680,SurfaceCompressionAgx,23445504);
    for (auto *s : {&padded,&tight,&agx,&tile}) retry(*s);
    for (auto *s : {&padded,&tile,&native,&full}) cursorRetry(*s);
    cursorRefusal(tile);
    for (bool hw : {false,true}) combinedRefusal(tile,full,hw);
    transitions(padded,tile,native,full);
    for (bool reused : {false,true}) preserve(padded,full,reused);
    lateRetry(tight);
    failuresAndDamage(native,tile);
    serviceFailure(padded,native);
    badGeometry(tile);
    rejectedTile(tile,true);
    rejectedTile(tile,false);
    NativeGopDisplay d;
    Job job{};
    uint32_t fence=0;
    job.base=&tile;
    tile.compression=SurfaceCompressionUniversal;
    tile.element=1024;
    tile.edge=16;
    CHECK(!d.waitFrame(job,fence) && !d.device.waits && !d.device.submissions);
    if (!failures) puts("PASS TM03 GOP -> V5 -> VIG0/1, 60-165 Hz, busy cursor, scale transitions, late retirement and wake");
}
} // namespace panel_flow
