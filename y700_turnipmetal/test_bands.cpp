// SPDX-License-Identifier: LicenseRef-MITNC-1.0
// The Python driver extracts the methods from the real generated GOP.
#include "CopyRows.h"
#include "GopScale.h"
#include "GopPanelPower.h"
#include "GopRefresh.h"
#include "Sm8750DpuFlipClient.h"
#include "CursorOp.h"
#include <functional>
#include <atomic>
#include <cassert>
#include <condition_variable>
#include <cstdio>
#include <cstdlib>
#include <map>
#include <mutex>
#include <thread>
#include <type_traits>
#include <vector>

using namespace gopcompose;
#ifdef Y700_TURNIP_DP
#include "DisplayCopy.h"
#include "DpFrame.h"
#else
namespace y700frame { enum class Layout {linear}; }
#endif
static std::mutex heap;
static std::map<void *, size_t> live;
static unsigned allocations, frees;
static bool refuseMemory;
static size_t allowance = SIZE_MAX;
void *IOMalloc(size_t n) {
    std::lock_guard guard(heap);
    ++allocations;
    if (refuseMemory || n > allowance) return nullptr;
    if (allowance != SIZE_MAX) allowance -= n;
    void *p = malloc(n);
    assert(p && live.emplace(p,n).second);
    memset(p, 0xa5, n);
    return p;
}
void IOFree(void *p, size_t n) {
    std::lock_guard guard(heap);
    assert(live.at(p) == n);
    live.erase(p);
    ++frees;
    free(p);
}

struct IOLock {
    std::mutex mutex;
    std::condition_variable cv;
};
static bool refuseLock;
static void *stopEvent, *slotEvent;
static unsigned slotWakeups;
static std::function<void()> idle;
static std::atomic<bool> waiting, holdWorker, held;
IOLock *IOLockAlloc() { return refuseLock ? nullptr : new IOLock; }
void IOLockFree(IOLock *l) { delete l; }
void IOLockLock(IOLock *l) { l->mutex.lock(); }
void IOLockUnlock(IOLock *l) { l->mutex.unlock(); }
void IOLockWakeup(IOLock *l, void *event, bool) {
    if (event == slotEvent) ++slotWakeups;
    l->cv.notify_all();
}
void IOLockSleep(IOLock *l, void *event, int) {
    std::unique_lock guard(l->mutex, std::adopt_lock);
    if (event == stopEvent) waiting = true;
    if (event == slotEvent) {
        guard.unlock();
        idle();
        guard.lock();
    } else l->cv.wait(guard);
    guard.release();
}

using wait_result_t = int;
using thread_t = void *;
enum { THREAD_UNINT, KERN_SUCCESS };
static std::vector<std::thread> workers;
static unsigned starts, failStart;
static uint32_t gCopyThreads = 6;
int kernel_thread_start(void (*entry)(void *, int), void *arg, thread_t *) {
    if (++starts == failStart) return -1;
    workers.emplace_back([=] {
        if (holdWorker && !held.exchange(true))
            while (holdWorker) std::this_thread::yield();
        entry(arg, 0);
    });
    return KERN_SUCCESS;
}
void thread_deallocate(thread_t) {}
void thread_terminate(thread_t) {}
thread_t current_thread() { return nullptr; }
uint64_t mach_absolute_time() { return 1; }
void absolutetime_to_nanoseconds(uint64_t t, uint64_t *ns) { *ns = t; }

struct NativeGopDisplay {
    struct { uint64_t v_width, v_height, v_rowBytes, v_depth = 32; } fVideo{};
    uint8_t *fScanout = nullptr;
    uint64_t fAbortSerial = 0;
    Tables tables;
    Tables *fTables = &tables;
    PanelState fPanel;
    IOLock *fCopyLock = IOLockAlloc();
    Slot fSlot;
    bool fCopyStop = false, fCopyThreadDone = false;
#ifdef Y700_TURNIP_DP
#include "test_dp_owner.inc"
#else
#include "test_retire.inc"
#endif
    void stopCopies();
#include "Members.inc"
    bool draw(const Plan &plan, const Job &job, const RowSource &baseRows, bool *copied,
              const RowSource &cursorRows = {}, const Overlay &o = {}, Rect onPanel = {});
};
#include "Worker.inc"

bool NativeGopDisplay::draw(const Plan &plan, const Job &job, const RowSource &baseRows, bool *copied,
                            const RowSource &cursorRows, const Overlay &o, Rect onPanel) {
    *copied = false;
    const bool haveBase = baseRows.bytes, haveCursor = cursorRows.bytes;
    const bool sample = false, thumb = false, halfFloat = baseRows.format == kFormatRGhA;
    uint64_t readNs = 0, convertNs = 0, writeNs = 0;
    FrameStats stats{};
    (void)readNs; (void)convertNs; (void)writeNs;
#include "Dispatch.inc"
    (void)scaled;
    return false;
}

void join() {
    for (auto &t : workers) t.join();
    workers.clear();
}
static unsigned errors;
void check(bool ok, const char *what) {
    if (!ok) { fprintf(stderr, "FAIL %s\n", what); ++errors; }
}

#ifdef Y700_TURNIP_DP
#include "test_dp_bands.inc"
#else
#ifdef Y700_BLANK_WAKE
#include "v100/blank-cases.inc"
#endif
int main() {
#ifdef Y700_BLANK_WAKE
    blankCases();
    return 0;
#endif
    for (unsigned mode=0; mode<24; ++mode) {
        NativeGopDisplay display;
        display.testRetirement(mode);
    }
    puts("PASS staged copyLoop: retirement, blank, queued swap, pending power, stop and repaint");
    NativeGopDisplay d;
    d.fTables->init();
    constexpr uint32_t w = 107, h = 9;
    std::vector<uint32_t> input(w*h), pixels(w*h, 0), glyph(8*6,0xffeeddcc);
    for (unsigned i = 0; i < input.size(); ++i) input[i] = 0xff220000u + i;
    d.fVideo = {w,h,w*4};
    d.fScanout = reinterpret_cast<uint8_t *>(pixels.data());
    const RowSource src{reinterpret_cast<uint8_t *>(input.data()),w*4,w,h,kFormatBGRA};
    const RowSource cursor{reinterpret_cast<uint8_t *>(glyph.data()),8*4,8,6,kFormatBGRA};
    const Rect whole = panelRect(w,h), now{96,0,8,6};
    const Overlay overlay{true,96,0,{0,0,8,6},0,0};
    Job j;
    j.kind = Job::kFull;
    j.base = src.bytes;
    const auto full = planJob(d.fPanel,j,{},whole);
    bool copied = true;
    refuseMemory = true;
    assert(d.draw(full,j,src,&copied) && !copied && !starts && live.empty());
    assert(pixels == std::vector<uint32_t>(w*h));
    refuseMemory = false;
    auto draw = [&](const Plan &plan, const RowSource &source) {
        const bool aborted = d.draw(plan,j,source,&copied);
        join();
        assert(!aborted && copied);
    };
    draw(full,src);
    assert(pixels == input);
    commitJob(d.fPanel,full,false,{});
    unsigned before = allocations;
    draw(full,src);
    fprintf(stderr,"repeat allocations %u\n", allocations-before);
    check(before == allocations && live.size() == 1, "warm unscaled frame allocated");
    // A damaged frame and a cursor move require all three rectangles.
    j.frameAll = false;
    j.frameDamage = {0,0,8,6};
    j.overlayChanged = true;
    d.fPanel.cursor = {32,0,8,6};
    const auto damage = planJob(d.fPanel,j,now,whole,true);
    assert(damage.count == 3 && damage.damage);
    for (unsigned y = 0; y < 6; ++y) input[w*y] = 0xff201900;
    auto old = pixels;
    const auto previousHeap = live;
    refuseMemory = true;
    const auto attempts = starts;
    assert(d.draw(damage,j,src,&copied,cursor,overlay,now) && !copied);
    assert(previousHeap == live && pixels == old && starts == attempts);
    abortedJob(d.fPanel,damage,now);
    // A disjoint update must redraw A after failed growth, with the old capacity.
    j.frameDamage = {12,0,7,6};
    input[12] = 0xff111111;
    const auto retry = planJob(d.fPanel,j,{},whole,true);
    check(retry.full, "allocation failure left a stale damage base");
    refuseMemory = false;
    before = allocations;
    draw(retry,src);
    check(before == allocations && pixels == input, "disjoint damage failed to recover the full image");
    std::fill(pixels.begin(),pixels.end(),0);
    const auto initial = starts;
    assert(!d.draw(damage,j,src,&copied,cursor,overlay,now) && copied);
    join();
    unsigned missing = 0;
    for (unsigned y=0; y<h; ++y)
        for (unsigned x=0; x<w; ++x) {
            const bool base = x<8 || (32<=x && x<40);
            const uint32_t want = y>=6 ? 0 : base ? input[y*w+x] : 96<=x && x<104 ? glyph[0] : 0;
            missing += pixels[y*w+x] != want;
        }
    fprintf(stderr,"damage bands %u, incorrect pixels %u\n",starts-initial+1,missing);
    check(!missing && starts-initial == 17, "truncated three-rectangle plan");
    // Synchronous execution after either creation failure must keep private rows.
    failStart = starts+2;
    draw(full,src);
    assert(pixels == input);
    std::fill(pixels.begin(),pixels.end(),0);
    refuseLock = true;
    draw(full,src);
    assert(pixels == input);
    refuseLock = false;
    d.fPanel.current = true;
    j.refresh = true;
    j.serial = d.fAbortSerial = 55;
    std::fill(pixels.begin(),pixels.end(),0);
    old = pixels;
    assert(d.draw(full,j,src,&copied) && !copied);
    join();
    assert(pixels == old && d.fPanel.current);
    j.refresh = false;
    draw(full,{});
    for (auto p : pixels) assert(p == kBlack);

    // Odd row widths and a wide, padded half-float source exercise both scale rows.
    for (uint32_t sw : {53u, 16384u, 109u}) {
        std::vector<uint64_t> half((sw+1)*4);
        for (unsigned i=0; i<half.size(); ++i)
            half[i] = (i&1 ? 0x3c00ull : 0x3800ull) << (16*((i/3)%3));
        const RowSource wide{reinterpret_cast<uint8_t *>(half.data()),(sw+1)*8,sw,4,kFormatRGhA};
        auto scaled = [&] {
            draw(full,wide);
            auto g = gopscale::resolve({},sw,4,w,h);
            std::vector<gopscale::Axis> map(w);
            for (uint32_t x=0; x<w; ++x) map[x]=gopscale::axis(x,0,w,0,sw);
            std::vector<uint32_t> a(sw), b(sw), output(w);
            std::vector<uint64_t> raw(sw);
            gopscale::Rows rows{a.data(),b.data()};
            for (uint32_t y=0; y<h; ++y) {
                gopscale::row(output.data(),raw.data(),y,0,w,wide,g,map.data(),rows,d.tables);
                assert(!memcmp(&pixels[y*w],output.data(),w*4));
            }
        };
        scaled();
        before = allocations;
        for (auto &p : half) p ^= 0x400;
        scaled();
        check(before == allocations && live.size() == 1, "warm scaled frame allocated");
    }
    // Keep the last worker outside composeBand while stopCopies waits for the copier.
    holdWorker = true;
    stopEvent = &d.fCopyThreadDone;
    before = frees;
    std::thread copier([&] {
        assert(!d.draw(full,j,src,&copied) && copied);
        assert(!holdWorker);
        d.done();
    });
    while (!held) std::this_thread::yield();
    std::thread stopper([&] { d.stopCopies(); });
    while (!waiting) std::this_thread::yield();
    {
        std::lock_guard guard(heap);
        check(!live.empty() && frees == before, "released workspace before join");
    }
    holdWorker = false;
    copier.join();
    stopper.join();
    join();
    d.stopCopies();
    assert(live.empty() && pixels == input);
    if (errors) return 1;
    puts("PASS staged bands: warm linear/scaled, 18 slices, OOM repaint, abort, private rows and stop");
}
#endif
