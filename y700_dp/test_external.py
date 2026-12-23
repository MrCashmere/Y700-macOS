# SPDX-License-Identifier: LicenseRef-MITNC-1.0
"""Exercise the generated external IOMFB's real transition methods on a mock DP service."""

from pathlib import Path
import subprocess
import sys
import tempfile


source = Path(sys.argv[1]).read_text()


def part(start, end):
    off = source.index(start)
    return source[off:source.index(end, off)]


assert 'fExtBackMap' not in source
assert 'constexpr uint64_t bytes = erhaidpext::kMappingBytes;' in source
assert 'fExtBufs[1] = fScanout + (erhaidpext::kFramebufferBPhys - erhaidpext::kFramebufferPhys);' in source
assert 'fRowBytes = erhaidpext::kMaxWidth * 8;' in source
assert 'fVideo.v_width * 4);' not in source
assert 'if (fExternal && !externalDoubleActive()) workerCount = 1;' in source
assert 'if (bandCount) {' in source and 'works[0].rect, job, &results[0]' in source
assert 'const uint32_t score = t.id == fCatalog.activeId ? 1000' in source
assert 'set_digital_out_mode(kColorID, fCatalog.activeId)' in source
assert 'memcpy(scanout +' not in source
for hook in ['writeRow(', 'linearRow(', 'scanoutFits(', 'expand565(', 'pack565(']:
    assert 'y700copy::'+hook in source

program = r'''
#include <DpExt.h>
#include <GopCompose.h>
#include <GopScale.h>
#include <cassert>
#include <cstdlib>
#include <cstring>
#include <type_traits>
#include <vector>
#include "DisplayCopyTest.h"
#define GOPLOG(...) ((void)0)
enum { kCurrentSwap, kSwapQueueFirst, kFenceQueueFirst };
enum { kDisplayWidth, kDisplayHeight };
enum { kIOReturnSuccess, kIOReturnBusy, kIOReturnBadArgument, kIOReturnNotReady, kIOReturnTimeout };
constexpr int kColorID = 1;
constexpr bool kOSBooleanFalse = false, kOSBooleanTrue = true;
using IOReturn = int;
using IOMFBSwapIORequest = uint8_t;
using IOLock = bool;
void *IOMalloc(size_t size) {return malloc(size);}
void IOFree(void *p, size_t) {free(p);}
uint64_t mach_absolute_time() {return 0;}
void absolutetime_to_nanoseconds(uint64_t t, uint64_t *out) {*out=t;}
void IOLockLock(bool *lock) { assert(!*lock); *lock = true; }
void IOLockUnlock(bool *lock) { assert(*lock); *lock = false; }
struct IOService {
    erhaidpext::Catalog live{};
    unsigned requests=0, vbls=0, flips=0;
    int poll=0, ack=0, present=0;
    IOReturn callPlatformFunction(const char *key, bool wait, void *a, void *b, void *c, void *d) {
        assert(!wait);
        if (!strcmp(key,"Y700DpFramebuffer")) {
            assert(a && b && !c && !d);
            if (!poll) *static_cast<erhaidpext::Catalog *>(b)=live;
            return poll;
        }
        if (!strcmp(key,"Sm8750DpTiming")) {
            assert(live.find(uintptr_t(a)) && uintptr_t(b)==live.generation && !c && !d);
            ++requests;
            return ack;
        }
        assert(uintptr_t(c)==live.generation && uintptr_t(d)==live.activeId && b);
        if (!strcmp(key,"Sm8750DpExtFlip")) {
            assert(erhaidpext::frame(uintptr_t(a)));
            ++flips;
        } else {
            assert(!strcmp(key,"Sm8750DpExtVblank") && uintptr_t(a)==700);
            ++vbls;
        }
        return present;
    }
};
struct NativeGopDisplay {
    IOService dp;
    IOService *ensureExtDp() {return &dp;}
    IOMFBSwapIORequest *queues[3]{};
    uint32_t dims[2]{};
    template<typename T> T &at(void *, unsigned index) {
        if constexpr (std::is_pointer_v<T>) return queues[index];
        else return dims[index];
    }
    template<typename ...Args> bool setProperty(Args...) {return true;}
    bool lock1=false,lock2=false;
    IOLock *fCopyLock=&lock1, *fSwapWaitLock=&lock2;
    bool fSwapWaitStopping=false, fCopyStop=false;
    unsigned fSubmittingSwaps=0;
    struct {bool idle=true; bool empty() {return idle;}} fInFlight;
    struct {unsigned serial=0;} fBusy;
    struct {bool busy=false;} fSlot;
    struct {unsigned v_width, v_height, v_rowBytes, v_depth;} fVideo{};
    bool fPackedLast=false;
    erhaidpext::Catalog fCatalog{};
    bool fExternal=true, fDpuNightShift=false, fExtOnline=false, fExtDoubleBuffer=false;
    bool fExtFlipWanted=true, fExtVblGate=false, fPlugged=false, fNeedFenced=false, fUnfinished=false;
    bool fExtDamageWanted=true, fDamageAuditOff=false;
    unsigned fDamageMode=0;
    uint64_t fLinearContent=0;
    uint32_t fDpAppliedTiming=0, fDpRequestedTiming=1000, fRefreshHz=60;
    uint64_t fCalibratedPeriodAbs=0, fVBLDue=0, fLastShape=0, fLastFullCompose=0;
    uint64_t fExtFlipStreak=0, fExtFlipFails=0, fExtFlips=0, fExtVblWaits=0, fExtLatchUsSum=0, fExtLatchUsMax=0;
    int fPanel=0, fExtFront=0, fExtBack=1;
    std::vector<uint8_t> backing=std::vector<uint8_t>(erhaidpext::kMappingBytes+16,17);
    uint8_t &a=backing[8], &b=backing[8+erhaidpext::kFramebufferBPhys-erhaidpext::kFramebufferPhys];
    uint8_t *fExtBufs[2]={&a,&b}, *fScanout=nullptr, *fScanoutTarget=nullptr;
    unsigned fExtPhys[2]={erhaidpext::kFramebufferPhys, erhaidpext::kFramebufferBPhys};
    const char *fExtFlipSymbol="Sm8750DpExtFlip", *fExtVblSymbol="Sm8750DpExtVblank";
    unsigned fExtVblLeadUs=700, connects=0, disconnects=0, refreshes=0;
    using Job = gopcompose::Job;
    using Rect = gopcompose::Rect;
    gopcompose::Tables tables{}, *fTables=&tables;
    uint64_t fAbortSerial=0;
    struct BandResult {uint64_t readNs=0, convertNs=0, writeNs=0; bool aborted=false;};
''' + part('    void composeBand(', '    const uint8_t *surfaceBytes(') + r'''
    gopcompose::Pipeline fPipe{};
    Job queued{};
    void queueRefresh(Job job) {queued=job; ++refreshes;}
    uint32_t fNeedFence=0, fRefreshPolicy=gopcompose::kRefreshOff;
    bool fFrameCovered=true, retiredFence=false;
    bool gpuRetired(uint32_t fence) {assert(fence==42); return retiredFence;}
    gopcompose::Verdict classify(const Job &job, bool retired=true) {
''' + part('    const bool panelFinished =', '    case gopcompose::Verdict::NotNeeded:') + r'''
        case gopcompose::Verdict::Draw: return gopcompose::Verdict::Draw;
        case gopcompose::Verdict::NotNeeded: return gopcompose::Verdict::NotNeeded;
        case gopcompose::Verdict::Unfinished: return gopcompose::Verdict::Unfinished;
        }
    }
    void nightShiftCall(const char *) {}
    void swap_begin_gated() {}
    bool createDisplayAttributes() {return !set_digital_out_mode(kColorID,fCatalog.activeId);}
    void hotPlug_notify(bool on) { if (on) ++connects; else ++disconnects; }
    bool externalIdle();
    void setExternalLayout(const erhaidpext::Timing &);
    void externalPlugPoll();
    bool requestDpTiming(uint32_t);
    IOReturn set_digital_out_mode(unsigned, unsigned);
    bool extFlipPresent();
''' + part('    bool externalDoubleActive() const', '    const char *logTag()') + r'''
    void finishForced() {
        const bool copied=true, forced=true, state=false;
        const bool *flipped=&state;
        const auto plan=gopcompose::planJob({},queued,{},gopcompose::panelRect(1920,1080));
        assert(plan.full && plan.count==1);
''' + part('    if (externalDoubleActive() && copied && (plan.full', '    if (!*flipped && plan.full && plan.count)') + \
    part('    if (*flipped || (plan.count && plan.full))', '    if (job.kind == Job::kFull)\n        fLinearContent') + r'''
    }
    bool copyAborted(int w, int h, bool forced=false) {
        struct {bool aborted=false;} state, *result=&state;
        Job job=forced ? queued : Job{};
        job.kind=w==8 && h==8 ? Job::kCursor : Job::kFull;
''' + part('    if (fExternal && fExtVblGate && job.kind', '    uint64_t mark = mach_absolute_time();') + r'''
        return result->aborted;
    }
};
''' + part('void NativeGopDisplay::composeBand(', 'void NativeGopDisplay::copyBandThreadMain(').replace(
    '__asm__ volatile("dsb sy" ::: "memory");', '') + \
    part('bool NativeGopDisplay::externalIdle()', '// AppleParavirtDisplay::clean_queue_gated:') + \
    part('IOReturn NativeGopDisplay::set_digital_out_mode(', '// AppleParavirtDisplay: dots per inch') + \
    part('bool NativeGopDisplay::extFlipPresent()', '\n}\n') + r'''
}
int main() {
    testDisplayCopy();
    NativeGopDisplay d;
    auto &dp=d.dp;
    auto &m=dp.live;
    auto poll=[&]{d.externalPlugPoll(); assert(!d.lock1 && !d.lock2);};
    auto mode=[&](unsigned id){return d.set_digital_out_mode(kColorID,id);};
    poll();
    assert(!d.fPlugged && !d.connects);
    m={1,3,1000,{erhaidpext::kTimings[0],
                 {1001,2560,1440,60,241500000,48,32,80,3,5,33,1},
                 {1002,1920,1080,120,297000000,88,44,148,4,5,36}}};
    poll(); poll();
    assert(d.fPlugged && d.connects==1 && d.fExtOnline && d.externalDoubleActive());
    assert(d.dims[0]==1920 && d.dims[1]==1080 && d.fVideo.v_rowBytes==7680);
    assert(d.extFlipPresent() && d.fScanout==&d.b);
    assert(mode(999)==kIOReturnBadArgument);
    for (auto &q:d.queues) {q=&d.a; assert(mode(1001)==kIOReturnBusy); q=nullptr;}
    d.fInFlight.idle=false; assert(mode(1001)==kIOReturnBusy); d.fInFlight.idle=true;
    d.fSubmittingSwaps=1; assert(mode(1001)==kIOReturnBusy); d.fSubmittingSwaps=0;
    d.fBusy.serial=1; assert(mode(1001)==kIOReturnBusy); d.fBusy.serial=0;
    d.fSlot.busy=true; assert(mode(1001)==kIOReturnBusy); d.fSlot.busy=false;
    assert(!dp.requests && d.fExtOnline && d.fScanout==&d.b);
    dp.ack=kIOReturnNotReady;
    assert(mode(1001)==kIOReturnNotReady && d.fExtOnline && d.externalDoubleActive());
    assert(d.dims[0]==1920 && d.fScanout==&d.b);
    dp.ack=0;
    d.fPipe.layers.surface[0]=&d.a;
    d.fNeedFenced=true;
    d.fNeedFence=42;
    assert(mode(1001)==0 && !d.fExtOnline && !d.externalDoubleActive());
    assert(mode(1002)==kIOReturnBusy && dp.requests==2);
    assert(d.fScanout==&d.a && d.fVideo.v_rowBytes==10240 && d.dims[1]==1440);
    dp.poll=kIOReturnBusy; poll(); dp.poll=0; poll();
    assert(!d.fExtOnline && !d.disconnects && !d.extFlipPresent());
    m.activeId=1001; poll();
    assert(d.fExtOnline && d.refreshes==1 && d.fExtVblGate && !d.extFlipPresent() && d.fPipe.damage);
    using gopcompose::Verdict;
    assert(d.queued.base==&d.a && d.classify(d.queued)==Verdict::Unfinished);
    d.retiredFence=true;
    assert(d.classify(d.queued)==Verdict::Draw);
    gopcompose::Job tick{};
    d.fPipe.refreshLeft=1;
    assert(d.fPipe.refreshJob(&tick) && tick.last && d.classify(tick)==Verdict::NotNeeded);
    assert(!d.copyAborted(2560,1440) && !d.copyAborted(8,8) && dp.vbls==1);
    dp.present=kIOReturnTimeout; assert(!d.copyAborted(2560,1440));
    dp.present=kIOReturnNotReady;
    assert(d.copyAborted(2560,1440,true) && d.fUnfinished);
    assert(mode(1002)==0); m.activeId=1002; poll();
    assert(d.fRefreshHz==120 && d.externalDoubleActive() && !d.fExtVblGate && !d.fPipe.damage);
    assert(d.refreshes==2 && d.classify(d.queued)==Verdict::Draw);
    assert(!d.fUnfinished);
    d.finishForced();
    assert(d.fUnfinished && d.fScanout==&d.a);
    for (int i=0; i<5; ++i) assert(!d.extFlipPresent());
    assert(d.externalDoubleActive() && !d.fExtFlipStreak);
    dp.present=0; d.finishForced();
    assert(!d.fUnfinished && d.fScanout==&d.b);
    assert(mode(1000)==0 && d.fScanout==&d.a);
    m.activeId=1000; d.fPipe.pending=true; poll(); d.fPipe.pending=false;
    assert(d.fUnfinished && d.fRefreshHz==60 && d.externalDoubleActive());
    assert(d.fPipe.retryJob(d.fUnfinished,&tick) && d.classify(tick)==Verdict::Draw);
    assert(mode(1001)==0);
    ++m.generation; d.fBusy.serial=2; poll();
    assert(!d.fPlugged && d.disconnects==1 && !d.fExtOnline && d.dims[0]==2560);
    d.fBusy.serial=0; d.fExtFlipWanted=false; poll();
    assert(d.fPlugged && d.connects==2 && d.dims[0]==1920 && d.fExtOnline);
    assert(!d.externalDoubleActive() && !d.fExtVblGate && !d.copyAborted(1920,1080) && dp.vbls==3);
    auto saved=m;
    m.count=0; poll(); assert(d.disconnects==2);
    m=saved; m.count=17; poll(); assert(!d.fPlugged);
    m=saved; m.items[2].id=1001; poll(); assert(!d.fPlugged);
    m=saved; m.items[1].width=3840; poll(); assert(!d.fPlugged);
    m=saved; m.generation=0; poll(); assert(!d.fPlugged);
    m=saved; poll(); assert(d.connects==3 && d.fPlugged);
    d.fExtFlipWanted=true; ++m.generation;
    m.items[m.count++]={1003,3840,2160,60,594000000,176,88,296,8,10,72};
    poll();
    assert(d.fExtOnline && d.externalDoubleActive() && d.a==17 && d.b==17);
    assert(d.extFlipPresent() && d.fScanout==&d.b);
    assert(mode(1003)==0 && !d.fExtOnline && !d.externalDoubleActive() && d.fScanout==&d.a);
    assert(d.fVideo.v_width==3840 && d.fVideo.v_height==2160 && d.fVideo.v_rowBytes==7680);
    assert(d.fVideo.v_depth==16 && d.fExtVblGate && !d.extFlipPresent());
    poll();
    assert(d.a==17 && d.b==17 && !d.fExtOnline);
    m.activeId=1003; m.items[3].width=1920; m.items[3].height=1080;
    poll();
    assert(!d.fExtOnline && d.a==17 && d.b==17);
    m.items[3].width=3840; m.items[3].height=2160;
    poll();
    assert(d.fExtOnline && d.fPackedLast && !d.externalDoubleActive() && !d.extFlipPresent());
    assert(d.a==0 && d.b==0 && d.backing.front()==17 && d.backing.back()==17);
    testPackedBand(d);
    d.a=55; d.b=66;
    poll();
    assert(d.a==55 && d.b==66);
    dp.ack=kIOReturnNotReady;
    assert(mode(1000)==kIOReturnNotReady && d.fExtOnline && d.fVideo.v_depth==16);
    assert(!d.externalDoubleActive() && d.fScanout==&d.a && d.a==55 && d.b==66);
    dp.ack=0;
    assert(mode(1000)==0 && !d.fExtOnline);
    m.activeId=1000; poll();
    assert(d.a==0 && d.b==0 && d.backing.front()==17 && d.backing.back()==17);
    assert(d.fExtOnline && d.externalDoubleActive() && d.fVideo.v_depth==32 && d.fVideo.v_rowBytes==7680);
}
'''

with tempfile.TemporaryDirectory(dir="/private/tmp",prefix="y700-external-") as tmp:
    binary = Path(tmp) / "test"
    subprocess.run(["xcrun", "clang++", "-std=c++20", "-O1", "-Wall", "-Wextra", "-Werror",
                    "-fsanitize=address,undefined", "-fno-sanitize-recover=all",
                    "-I", str(Path(sys.argv[1]).resolve().parent), "-I", str(Path(__file__).resolve().parent),
                    "-x", "c++", "-", "-o", str(binary)],
                   input=program, text=True, check=True)
    subprocess.run([binary], check=True)
print("external IOMFB transitions, layout and present guards PASS")
