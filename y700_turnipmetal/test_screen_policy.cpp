// SPDX-License-Identifier: LicenseRef-MITNC-1.0
// Enter the other copy worker while the GPU still owns the first request.
#include "Frame.h"
#include "GopFence.h"
#include "GopRefresh.h"
#include "GopScale.h"
#include <cassert>
#include <cstdio>
#include <functional>
#include <initializer_list>
#ifdef Y700_TURNIP_DP
#include "DpFrame.h"
#endif

using IOReturn = int;
enum { kIOReturnSuccess, kIOReturnTimeout, kIOReturnNotReady, kIOReturnAborted, kIOReturnNotResponding };
using gopcompose::Job;
using gopcompose::Rect;
using IOSurface = SurfacePlane;
static auto y700Image(const IOSurface *s) { return y700frame::classify(*s); }
#if defined(Y700_TURNIP_PANEL) && defined(Y700_TM03)
static auto ioSurfaceWidth(const IOSurface *s) { return s->width; }
static auto ioSurfaceHeight(const IOSurface *s) { return s->height; }
static auto ioSurfaceCompressionTypeOfPlane(const IOSurface *s, int) { return s->compressionType; }
static auto ioSurfacePlaneBytesPerElement(const IOSurface *s, int) { return s->bytesPerElement; }
#endif

static constexpr uint64_t start = 1000000000, last = start - 1000000;
static uint64_t mach_absolute_time() { return start; }
static void nanoseconds_to_absolutetime(uint64_t ns, uint64_t *t) { *t = ns; }
static void absolutetime_to_nanoseconds(uint64_t t, uint64_t *ns) { *ns = t; }
struct IOService {
    int callPlatformFunction(const char *, bool, void *, void *, void *, void *);
};
struct NativeGopDisplay {
    IOService service;
    IOService *ensureGpu() { return &service; }
    const char *fGpuFrameSymbol = kGpuFrameFunction;
    unsigned hz;
    uint64_t fVsyncAbs = last, fGpuWaits = 0, fGpuWaitNs = 0, fGpuWaitMaxNs = 0, fGpuNotRetired = 0;
    bool fPanelRejected = false, fFlipMode = true;
    gopfence::Outcome fLastFence{};
    uint64_t effectivePeriodAbs() const { return goprefresh::periodNs(hz); }
    bool extFrameActive(unsigned, unsigned) const { return false; }
    bool waitFrame(const Job &, uint32_t &);
};
#include "Wait.inc"

#ifdef Y700_TURNIP_DP
bool externalWait(unsigned hz, const Job &job, uint32_t &fence) {
    NativeGopDisplay dp{};
    dp.hz = hz;
    return dp.waitFrame(job, fence);
}
#else
bool externalWait(unsigned, const Job &, uint32_t &);
static IOSurface base{0,1524,2432,6144,4,1,0,1,6144*2432}, cursor{0,32,32,128,4,1,0,1,4096};
static Job job;
static unsigned votes, calls, waits, hints;
static int failure;
static uint64_t expectedPeriod, expectedDeadline;
static std::function<void(int)> duringWait;
static uint64_t uptime = start;
static bool videoTimeout;

#include "GpuRun.inc"
struct GpuDevice {
    int waitSurface(const void *s, uint64_t deadline, GpuRun *run) {
        assert(deadline == expectedDeadline);
        ++waits;
        if (s == &base) {
            assert(!run->seq);
            *run = {1, start-1, start};
            if (duringWait) {
                auto nested = duringWait;
                duringWait = nullptr;
                nested(kIOReturnTimeout);
                nested(kIOReturnSuccess); // The other worker's error must not release this reader's slot.
            }
            if (videoTimeout) {
                uptime = deadline;
                expectedDeadline += 20000000;
                return kIOReturnTimeout;
            }
            return kIOReturnSuccess;
        }
        assert(s == &cursor && run->seq == 1);
        run->seq = 2;
        return failure;
    }
};
static GpuDevice gpu;
static GpuDevice *GpuPublished() { return &gpu; }
static uint64_t a830AbsToNs(uint64_t n) { return n; }
static void adreno830_dcvs_frame(uint64_t since, uint64_t done, uint64_t due, uint64_t period) {
    assert(since == start-1 && done == start && period == expectedPeriod);
    assert(due == last + period - 500000);
    ++votes;
}
#include "GpuWait.inc"

int IOService::callPlatformFunction(const char *key, bool wait, void *p, void *b, void *c, void *d) {
    assert(!strcmp(key, kGpuFrameFunction) && !wait && !b && !c && !d);
    auto &frame = *static_cast<GpuFrame *>(p);
    assert(frame.surfaces[0] == &base && frame.surfaces[1] == &cursor);
    assert(frame.deadline == expectedDeadline && frame.period == expectedPeriod);
    if (frame.wanted) {
        assert(frame.wanted == last + frame.period - 500000);
        ++hints;
    }
    ++calls;
    return sm8750_gpu_frame_wait(&frame);
}

using OSObject = IOSurface;
struct EncHostSession { void *lock; bool stopping, invalidating, firstError; };
static void IOLockLock(void *) {}
static void IOLockUnlock(void *) {}
static void clock_get_uptime(uint64_t *t) { *t = uptime; }
#include "VideoWait.inc"

static void submit(bool dp, unsigned hz, bool poll, int status) {
    const auto oldPeriod = expectedPeriod, oldDeadline = expectedDeadline;
    const auto oldFailure = failure;
    expectedPeriod = 1000000000ull / hz;
    expectedDeadline = poll ? start : start + 2000000000ull;
    failure = status;
    Job request = job;
    request.refresh = poll;
    uint32_t fence = 0;
    NativeGopDisplay panel{};
    panel.hz = hz;
    const bool ok = dp ? externalWait(hz,request,fence) : panel.waitFrame(request,fence);
    assert(ok == (status == kIOReturnSuccess) && fence == 2);
    if (!dp) assert(panel.fGpuNotRetired == unsigned(!ok));
    expectedPeriod = oldPeriod;
    expectedDeadline = oldDeadline;
    failure = oldFailure;
}

int main() {
    job.kind = Job::kFull;
    job.base = &base;
    job.overlay = &cursor;
    const struct { unsigned panel, dp; } rates[] = {{120,240},{165,60},{120,120}};
    for (auto pair : rates) for (bool outerDp : {false,true}) {
        const unsigned first = outerDp ? pair.dp : pair.panel, second = outerDp ? pair.panel : pair.dp;
        for (bool poll : {false,true}) for (int status : {kIOReturnSuccess,kIOReturnTimeout,kIOReturnAborted}) {
            calls = waits = votes = hints = 0;
            duringWait = [=](int rc) { submit(!outerDp,second,rc==kIOReturnTimeout,rc); };
            submit(outerDp,first,poll,status);
            assert(!duringWait && waits == 6 && calls == 3 && hints == 1);
            assert(votes == unsigned(status == kIOReturnSuccess));
            submit(!outerDp,second,false,kIOReturnSuccess);
            assert(waits == 8 && calls == 4 && hints == 2 && votes == 1 + unsigned(status == kIOReturnSuccess));
        }
    }
    EncHostSession session{};
    const unsigned before = votes, priorWaits = waits;
    expectedDeadline = start + 20000000;
    assert(y700WaitInput(&session,&base) && votes == before && waits == priorWaits + 1);
    session.stopping = true;
    assert(!y700WaitInput(&session,&base) && waits == priorWaits + 1);
    session.stopping = false;
    videoTimeout = true;
    assert(!y700WaitInput(&session,&base) && votes == before);
    assert(uptime == start + 900000000 && waits == priorWaits + 1 + 45);
    puts("PASS TM03 shared GPU hint, independent fences, bounded swap, refresh poll, error handoff and VT");
}
#endif
