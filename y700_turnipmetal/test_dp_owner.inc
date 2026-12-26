// SPDX-License-Identifier: LicenseRef-MITNC-1.0
// Kernel interfaces around the real external layout, polling, dispatch and present methods.
using IOSurface = RowSource;
using IOReturn = int;
enum { kIOReturnSuccess, kIOReturnNotReady, kIOReturnBusy, kIOReturnTimeout, kIOReturnBadArgument };
enum { kCurrentSwap, kSwapQueueFirst, kFenceQueueFirst };
enum { kDisplayWidth, kDisplayHeight, kColorID = 100 };
enum { kErhaiTraceUnfinished, kErhaiTraceFlipRequest, kErhaiTraceFlipDone };
struct IOService {
    erhaidpext::Catalog live{};
    unsigned waits = 0, presents = 0, requests = 0;
    int vbl = 0, present = 0, status = 0;
    int callPlatformFunction(const char *key, bool sync, void *a, void *b, void *c, void *d) {
        assert(!sync);
        if (!strcmp(key,"Y700DpFramebuffer")) {
            assert(a && b && !c && !d);
            *static_cast<erhaidpext::Catalog *>(b) = live;
            return status;
        }
        if (!strcmp(key,"Sm8750DpTiming")) {
            assert(uintptr_t(b)==live.generation && live.find(uintptr_t(a)) && !c && !d);
            ++requests;
            return kIOReturnSuccess;
        }
        assert(uintptr_t(c) == live.generation && uintptr_t(d) == live.activeId);
        if (!strcmp(key,"vbl")) {
            assert(uintptr_t(a)==700 && b);
            ++waits;
            return vbl;
        }
        assert(!strcmp(key,"flip") && b);
        const auto &r = *static_cast<y700frame::Present *>(b);
        assert(r.width == live.find(live.activeId)->width && r.height == live.find(live.activeId)->height);
        assert(y700window::supported(r.width,r.height) ? !a : erhaidpext::frame(uintptr_t(a)));
        ++presents;
        return present;
    }
} dp;

bool fExternal = true, fPlugged = false, fExtOnline = false, fExtDoubleBuffer = false;
bool fExtTiled = false, fExtVblGate = false, fExtDamageWanted = true, fExtFlipWanted = true, fPackedLast = false;
uint32_t fExtDirect = 0, fExtFront = 0, fExtBack = 1, fExtVblLeadUs = 700;
uint64_t fExtVblWaits = 0, fExtFlips = 0, fExtFlipFails = 0, fExtFlipStreak = 0;
uint64_t fExtLatchUsSum = 0, fExtLatchUsMax = 0;
uint32_t fExtPhys[2] = {erhaidpext::kFramebufferPhys, erhaidpext::kFramebufferBPhys};
const char *fExtFlipSymbol = "flip", *fExtVblSymbol = "vbl";
uint8_t *fExtBufs[2]{}, *fScanoutTarget = nullptr;
erhaidpext::Catalog fCatalog{};
y700frame::Present fExtPending{};
uint32_t fDpRequestedTiming = 0, fDpAppliedTiming = 0, fRefreshHz = 0;
uint64_t fCalibratedPeriodAbs = 0, fLinearContent = 0, fLastShape = 0, fVBLDue = 0, fLastFullCompose = 0;
bool fFrameCovered = false, fUnfinished = false, fNeedFenced = false;
bool fDamageAuditOff = false, fAuditFailedNow = false, fFlipMode = false, fDpu = false, fHwCursor = false;
unsigned fRefreshPolicy = kRefreshOff, fNeedFence = 0, fRefreshSkipped = 0, fRefreshAborts = 0;
unsigned fDamageMode = 0, fDamageFullS = 0, fDamageNothing = 0, fCursorJobs = 0;
unsigned fFlips = 0, fFlipCopies = 0, fCursorForced = 0, fHardwareScaledFrames = 0, fHardwareScaleRefusals = 0;
unsigned fWholeNoRegion = 0, fWholeUncovered = 0, fWholePeriodic = 0, fWholeOther = 0;
unsigned fUnfinishedTotal = 0, fUnfinishedJobs = 0, fRetries = 0;
int fCursorX = 0, fCursorY = 0, fTrace = 0;
IOSurface *fFlippedSurface = nullptr;
BaseGeometry fFlippedGeometry{};
Pipeline fPipe;
static constexpr bool kOSBooleanTrue = true, kOSBooleanFalse = false;
void queueRefresh(const Job &j) {
    Job displaced;
    assert(offer(fSlot,j,&displaced) == Offer::Taken);
}
void swap_begin_gated() {
    Job refresh;
#include "Retry.inc"
}
void setProperty(const char *,uint64_t,unsigned = 0) {}
void PE_parse_boot_argn(const char *,void *,size_t) {}
void hotPlug_notify(bool) {}
bool createDisplayAttributes() { return true; }
struct IOMFBSwapIORequest {};
IOMFBSwapIORequest *queues[3]{};
uint32_t dims[2]{};
template<class T> T &at(NativeGopDisplay *,unsigned index) {
    if constexpr (std::is_pointer_v<T>) return queues[index];
    else return dims[index];
}
InFlight<IOMFBSwapIORequest,4> fInFlight;
Busy fBusy;
IOLock swapLock, *fSwapWaitLock = &swapLock;
bool fSwapWaitStopping = false, fDpuNightShift = false;
uint32_t fSubmittingSwaps = 0;
void nightShiftCall(const char *) { assert(false); }
IOService *ensureExtDp() { return &dp; }
uint8_t *fRow = nullptr;
uint32_t *fLine = nullptr, *fOverlayRow = nullptr;
uint64_t fRowBytes = 0;
void releaseJob(const Job &) { assert(false); }
void setFlippedSurface(const RowSource *s,BaseGeometry) { assert(!s); }
void nanoseconds_to_absolutetime(uint64_t t, uint64_t *n) { *n = t; }
void erhaiTrace(int,int,uint32_t,uint32_t = 0,uint32_t = 0) {}
uint32_t ioSurfaceWidth(IOSurface *p) { return p->width; }
uint32_t ioSurfaceHeight(IOSurface *p) { return p->height; }
void overlayOf(IOSurface *p,int32_t x,int32_t y,Overlay *o) {
    if (p) *o = {true,x,y,panelRect(p->width,p->height),0,0};
}
y700frame::Image y700Image(IOSurface *) { return {y700frame::Layout::linear}; }
bool extCompressed(IOSurface *,IOSurface *,const Overlay &,Rect) { assert(false); }
bool waitFrame(const Job &,uint32_t &) { assert(false); }
template<class ...Args> bool dpuFlip(Args...) { assert(false); }
bool compose(const Plan &p,const Job &job,IOSurface *base,IOSurface *cursor,const Overlay &o,Rect clip,bool *copied) {
    return draw(p,job,base ? *base : RowSource{},copied,cursor ? *cursor : RowSource{},o,clip);
}
#define GOPLOG(...) ((void)0)
#include "External.inc"
#undef GOPLOG
