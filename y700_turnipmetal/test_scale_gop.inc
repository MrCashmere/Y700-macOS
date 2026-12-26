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
enum { kIOReturnSuccess, kIOReturnTimeout, kIOReturnNotReady };
static unsigned gFlipLossless = 1;
static uint64_t mach_absolute_time() { return 1; }
static void nanoseconds_to_absolutetime(uint64_t t, uint64_t *n) { *n=t; }
static void absolutetime_to_nanoseconds(uint64_t t, uint64_t *n) { *n=t; }
struct OSDictionary {};
struct IOService : Rig {
    static OSDictionary *serviceMatching(const char *) { return nullptr; }
    static IOService *copyMatchingService(OSDictionary *) { return nullptr; }
    bool timeout = false;
    unsigned waits = 0, submissions = 0;
    int callPlatformFunction(int symbol, bool, void *arg, void *handoff, void *, void *) {
        if (symbol == 1) { ++waits; return timeout ? kIOReturnTimeout : kIOReturnSuccess; }
        ++submissions;
        f.request(*static_cast<Sm8750DpuFlipRequest *>(arg),
                  uintptr_t(handoff) == kSm8750DpuFlipProducerComplete);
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
    struct Event { void interruptOccurred(void *, void *, int) {} } *fJobDone = nullptr;
    unsigned fFlips = 0, fHardwareScaledFrames = 0, fHardwareScaleRefusals = 0;
    bool fLosslessLayoutLogged = false, fFrameCovered = false, fFlipMode = true, fHwCursor = true;
    bool fUnfinished = false, fDamageMode = true, fDamageAuditOff = false;
    PanelState fPanel{};
    gopfence::Outcome fLastFence{};
    uint64_t effectivePeriodAbs() { return 6060606; }
    bool waitFrame(const Job &, uint32_t &);
    bool dpuFlip(IOSurface *, Sm8750DpuFlipRequest *, bool, const BaseGeometry *, bool, IOSurface *,
                 const Overlay *, const Rect *);
    void setProperty(const char *, unsigned, unsigned) {}
    void setFlippedSurface(IOSurface *s, BaseGeometry g) { fFlippedSurface=s; fFlippedGeometry=g; }
    void overlayOf(IOSurface *s,int,int,Overlay *) { CHECK(!s); }
    void clearDroppedBase(const Job &j) { CHECK(j.base); }
    bool compose(const Plan &,const Job &,IOSurface *s,IOSurface *,const Overlay &,const Rect &,bool *copied) {
        CHECK(!y700Image(s).tiled());
        lastCopy = s;
        *copied=true;
        ++fCopies;
        return false;
    }
    void runJob(const Job &,bool,bool,bool *);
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
    d.device.f.revert("end");
    CHECK(!d.device.hw.liveCookies);
}

static void exercise() {
    IOSurface padded(0x8d0000000ull,1524,2432,6144), tight(0x8e0000000ull,1524,2432,6096);
    IOSurface agx(0x8f0000000ull,1524,2432,6144,SurfaceCompressionAgx);
    IOSurface tile(0x900000000ull,1524,2432,6144,SurfaceCompressionAgx,15020032);
    for (auto *s : {&padded,&tight,&agx,&tile}) retry(*s);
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
    if (!failures) puts("PASS TM03 scaled GOP -> V5 -> VIG0/1, AGX rows + UBWC, GPU retry held for 31 ticks");
}
} // namespace panel_flow
