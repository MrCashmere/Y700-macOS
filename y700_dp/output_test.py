# SPDX-License-Identifier: LicenseRef-MITNC-1.0
"""Exercise the generated output engine under mock MMIO, after prepare.py."""

from pathlib import Path
import subprocess
import sys
from tempfile import TemporaryDirectory


STUBS = r'''
#include <cassert>
#include <cstdio>
#include <initializer_list>
#include <Y700Dp.h>
#include <SplitPlan.h>
#include <Sm8750DpOut.h>

struct IOMemoryMap {};
struct IOLock { bool held = false; };
static IOLock lock;
static IOLock *IOLockAlloc() { return &lock; }
static void IOLockLock(IOLock *p) { assert(!p->held); p->held = true; }
static void IOLockUnlock(IOLock *p) { assert(p->held); p->held = false; }
static void IOLog(const char *, ...) {}
static bool connected = true;
extern "C" int y700_dp_current() { return connected; }
static uint64_t now;
static uint64_t mach_absolute_time() { return now; }
static void absolutetime_to_nanoseconds(uint64_t x, uint64_t *out) { *out = x; }
static void IODelay(unsigned us) { now += us * 1000ull; }
static void IOSleep(unsigned ms) { IODelay(ms * 1000u); }
'''

MMIO = r'''
uint32_t regs[kMdpBytes/4];
bool stuckStop, stuckFlush, stuckFrame, unplugOnEnable, underrunOnEnable, stuckMerge;
uint64_t latchTime, boundaryTime;
unsigned writes, starts, secondaryWrites;
uint32_t badLatch, lastFlush, lastMerge;
uint32_t &reg(uint32_t off) {
    assert(off < kMdpBytes && !(off & 3u));
    return regs[off/4];
}
uint32_t mmioRd(uint32_t off) {
    assert(lock.held);
    if (off == kCtl1+kCtlFlush && !stuckFlush && now >= latchTime) reg(off) = 0;
    if (off == kIntf0+kIntfFrameCount && !stuckFrame) ++reg(off);
    if (off == kIntf0+kIntfLineCount && boundaryTime && now >= boundaryTime)
        return gTiming.vTotal - 1;
    if (badLatch && off == badLatch && reg(kIntf0+kIntfEn)) return 0;
    return reg(off);
}
void mmioWr(uint32_t off, uint32_t v) {
    assert(lock.held);
    const bool secondary = off/4096 == kDma1/4096 || off/4096 == kLm5/4096 ||
        off == kMerge2+kMergeMode || off == kCtl1+kMergeActive || off == kCtl1+kMergeFlush;
    if (secondary) { assert(gTiming.dual); ++secondaryWrites; }
    assert(secondary || off == kTopIntrClear || off/4096 == kIntf0/4096 ||
           off/4096 == kCtl1/4096 || off/4096 == kDma0/4096 || off/4096 == kLm4/4096);
    ++writes;
    if (!(stuckMerge && off==kMerge2+kMergeMode && !v)) reg(off) = v;
    if (off == kTopIntrClear) reg(kTopIntrStatus) &= ~v;
    if (off == kCtl1+kMergeFlush) lastMerge = v;
    if (off == kCtl1+kCtlFlush) {
        lastFlush = v;
        if (v & (1u<<23)) { assert(lastMerge == 4); lastMerge = 0; }
    }
    if (off == kIntf0+kIntfEn) {
        if (v || !stuckStop) reg(kIntf0+kIntfStatus) = v;
        if (v) { ++starts; if (unplugOnEnable) connected = false; }
        if (v && underrunOnEnable) reg(kTopIntrStatus) |= kIntrIntf0Underrun;
    }
}
void note(const char *, ...) {}
bool ensureMappedLocked() { gMdp = reinterpret_cast<uint8_t *>(regs); return true; }
'''

TESTS = r'''
int main() {
    using namespace sm8750dpout;
    using namespace sm8750dp;
    constexpr uint32_t A = erhaidpext::kFramebufferPhys, B = erhaidpext::kFramebufferBPhys;
    auto mode = [](DpTiming t) {
        EdidInfo e{};
        e.modeCount = 1;
        e.modes[0] = {t,0,true};
        const auto modes = buildDpExternalModes(e, {kDpHbr3Khz,4}, DpPixelFormat::Rgb8);
        assert(modes.count == 1);
        return modes.modes[0];
    };
    const auto hd = mode({148500,1920,280,88,44,1080,45,4,5,true,true});
    const auto q60 = mode({241700,2560,160,48,32,1440,41,3,5,true,false});
    const auto q120 = mode({486330,2560,160,32,64,1440,50,3,5,true,false});
    const auto q144 = mode({580080,2560,160,48,32,1440,41,3,5,true,false});
    const auto hd24 = mode({74250,1920,830,638,44,1080,45,4,5,true,true});
    assert(!active() && !flipTo(A));
    reg(kCtlBase+kCtlPipeActive) = kDma0ActiveBit;
    assert(!start(hd) && !writes);
    reg(kCtlBase+kCtlPipeActive) = 0;
    // Single pixel must not probe disabled split-only registers.
    reg(kMerge2)=reg(kMerge2+kMergeMode)=reg(kCtl1+0xe8)=UINT32_MAX;
    assert(start(hd) && active() && frameCount());
    reg(kMerge2)=reg(kMerge2+kMergeMode)=reg(kCtl1+0xe8)=0;
    assert(reg(kDma0+kYStride0) == 7680 && reg(kDma0+kSrc0Addr) == A);
    assert(flipTo(B) && gFrontPhys == B && reg(kDma0+kSrc0Addr) == B);
    resetFront();
    unsigned before = writes;
    assert(start(hd) && gFrontPhys == B && !flipTo(A + 4) && !flipTo(0xfffffffcu));
    auto bad = q60;
    bad.horizontal.total++;
    assert(!start(bad));
    bad = q60; bad.pixelHz = 600001000;
    assert(!start(bad));
    bad = q60; bad.horizontal.active += 16; bad.horizontal.total += 16;
    assert(!start(bad));
    assert(!start(mode({594000,3840,560,176,89,2160,90,8,10,true,true})));
    assert(writes == before && gFrontPhys == B);

    stuckStop = true;
    stop(); resetFront();
    assert(active() && !flipTo(A) && !start(q60) && gFrontPhys == B && starts == 1);
    assert(reg(kDma0+kYStride0) == 7680 && reg(kDma0+kSrc0Addr) == B);
    stuckStop = false;
    stop();
    assert(!active() && gFrontPhys == A);
    for (auto &q : {q60, q144, q120}) {
        before = starts;
        assert(start(q) && starts == before + 1 && frameCount());
        constexpr uint32_t size = (1440u << 16) | 2560u;
        assert(reg(kDma0+kSrcSize) == size && reg(kDma0+kOutSize) == size);
        for (unsigned ext : kPixExt) assert(reg(kDma0+ext+8) == size);
        assert(reg(kLm4+kLmOutSize) == size && reg(kDma0+kYStride0) == 10240);
        assert(reg(kDma0+kSrc0Addr) == A && gFrontPhys == A);
        const auto &h = q.horizontal, &v = q.vertical;
        const uint32_t left = h.syncWidth + h.backPorch;
        const uint32_t top = (v.syncWidth + v.backPorch) * h.total + left;
        assert(reg(kIntf0+kIntfConfig2) == kIntfCfg2DataHctl);
        assert(reg(kIntf0+kIntfDataHctl) == (((left + 2559u) << 16) | left));
        assert(reg(kIntf0+kIntfVsyncPeriod) == unsigned(h.total) * v.total);
        assert(reg(kIntf0+kIntfActVStart) == top);
        assert(reg(kIntf0+kIntfActVEnd) == top + 1440u * h.total - 1);
        before = writes;
        assert(!flipTo(A) && !flipTo(B) && writes == before);
        auto &line = reg(kIntf0+kIntfLineCount);
        unsigned waited = 0;
        line = v.total;
        assert(!waitFrameLead(100,&waited) && !waited);
        line--;
        assert(waitFrameLead(100,&waited) && !waited);
        line = 0;
        boundaryTime = now + 3000000;
        assert(waitFrameLead(100,&waited) && waited == 3000);
        boundaryTime = 0;
        assert(!waitFrameLead(100,&waited) && waited == 25000);
    }
    assert(start(mode({600000,2560,160,48,32,1440,41,3,5,true,false})));
    stop();
    assert(!secondaryWrites);
    const auto q200 = mode({805660,2560,160,48,32,1440,41,3,5,true,false});
    const auto q240 = mode({972680,2560,160,48,32,1440,50,3,5,true,false});
    const auto uhd = mode({594000,3840,560,176,88,2160,90,8,10,true,true});
    const auto uhd30 = mode({297000,3840,560,176,88,2160,90,8,10,true,true});
    const auto uhd24 = mode({297000,3840,1660,1276,88,2160,90,8,10,true,true});
    auto conflicts = [&](unsigned off, unsigned value) {
        const auto old=reg(off);
        reg(off)=value;
        const auto n=writes;
        assert(!start(uhd) && !start(q240) && !active() && writes==n && !lock.held);
        reg(off)=old;
    };
    for (unsigned i=0; i<6; ++i) {
        const uint32_t ctl=kCtlBase+i*kCtlStride;
        conflicts(ctl+kCtlLayerActive,32);
        conflicts(ctl+kCtlPipeActive,2);
        conflicts(ctl+kCtlFetchActive,2);
        conflicts(ctl+kCtlIntfActive,1);
        conflicts(ctl+kMergeActive,4);
    }
    conflicts(kMerge2+kMergeMode,3);
    conflicts(kMerge2,1);
    for (unsigned off : {0xe8u,0xecu,0xf0u,0xf8u,kCtlIntfMaster}) conflicts(kCtl1+off,1);
    for (unsigned i=1; i<=3; ++i) {
        const unsigned intf=kIntf0+kIntfStride*i;
        reg(intf+kIntfEn)=1;
        conflicts(intf+kIntfMux,4);
        conflicts(intf+kIntfMux,5);
        reg(intf+kIntfEn)=0;
    }
    reg(kCtlBase+kCtlLayerActive)=3;
    reg(kCtlBase+kCtlPipeActive)=reg(kCtlBase+kCtlFetchActive)=0x30000;
    reg(kCtlBase+kCtlIntfActive)=6;
    reg(kIntf0+kIntfStride+kIntfEn)=reg(kIntf0+2*kIntfStride+kIntfEn)=1;
    reg(kIntf0+2*kIntfStride+kIntfMux)=1;
    reg(kTopIntrStatus)=kIntrIntf0Underrun; // old interrupt must not poison the new mode
    for (auto &q : {q200, q240, uhd, uhd30, uhd24}) {
        assert(start(q) && active() && frameCount() && !flipTo(B));
        const auto &h=q.horizontal,&v=q.vertical;
        const bool packed=h.active==3840;
        const bool wide=gTiming.pixelHz==q.pixelHz/2;
        const unsigned half=h.active/2;
        const unsigned total=wide?h.total/2:h.total;
        const unsigned sync=wide?h.syncWidth/2:h.syncWidth;
        const unsigned intfWidth=wide?half:h.active;
        const unsigned left=wide ? (h.syncWidth+h.backPorch+h.frontPorch)/2
                                 : h.syncWidth+h.backPorch;
        const unsigned top=(v.syncWidth+v.backPorch+(wide?v.frontPorch:0))*total+left;
        const unsigned size=(unsigned(v.active)<<16)|half;
        assert(gTiming.pixelHz==q.pixelHz/(wide?2:1) && gTiming.hTotal==total);
        assert(gTiming.hfp==(wide?0u:h.frontPorch) && gTiming.vfp==(wide?0u:v.frontPorch));
        assert(reg(kIntf0+kIntfConfig2)==(wide?0x11u:0x10u) && reg(kIntf0+kIntfPanelFormat)==0x213f);
        assert(reg(kIntf0+kIntfHsyncCtl)==((total<<16)|sync));
        assert(reg(kIntf0+kIntfVsyncPeriod)==v.total*total && reg(kIntf0+kIntfVsyncWidth)==v.syncWidth*total);
        for (auto off : {kIntfDataHctl,kIntfActHctl,kIntfDispHctl})
            assert(reg(kIntf0+off)==(((left+intfWidth-1)<<16)|left));
        assert(reg(kIntf0+kIntfDispVStart)==top && reg(kIntf0+kIntfActVStart)==top);
        assert(reg(kIntf0+kIntfDispVEnd)==total*(v.total-(wide?0u:v.frontPorch))-1-(wide?0u:h.frontPorch));
        assert(reg(kIntf0+kIntfActVEnd)==top+unsigned(v.active)*total-1);
        assert((reg(kIntf0+kIntfMux)&15)==4 && reg(kMerge2+kMergeMode)==3);
        assert(reg(kCtl1+kMergeActive)==4 && reg(kCtl1+kCtlLayerActive)==0x30);
        assert(reg(kCtl1+kCtlPipeActive)==3 && reg(kCtl1+kCtlFetchActive)==3);
        assert(lastFlush==0x80921c00 && !lastMerge);
        for (unsigned i=0; i<2; ++i) {
            const unsigned dma=i?0x26000:0x24000,lm=i?0x49000:0x48000;
            assert(reg(dma+kSrc0Addr)==A && reg(dma+kYStride0)==(packed?7680u:10240u));
            assert(reg(dma+kSrcFormat)==(packed?0x22216u:0x236ffu));
            assert(reg(dma+kUnpack)==(packed?0x20001u:0x3020001u));
            assert(reg(dma+kSrcXy)==i*half && reg(dma+kOutXy)==i*half);
            assert(reg(dma+kSrcSize)==size && reg(dma+kOutSize)==size);
            for (auto ext:kPixExt) assert(reg(dma+ext+8)==size);
            assert(reg(lm+kLmOutSize)==size && (reg(lm+kLmOpMode)>>31)==i);
            assert(reg(lm+lmStage(0)+kLmFgSrcSel)==0x100);
        }
    }
    stuckStop=true;
    stop();
    assert(active() && !start(hd) && reg(kMerge2+kMergeMode)==3 && reg(kCtl1+kCtlLayerActive)==0x30);
    stuckStop=false;
    stuckMerge=true;
    stop();
    assert(active() && !start(hd) && !frameCount() && reg(kMerge2+kMergeMode)==3);
    stuckMerge=false;
    stop();
    assert(!active() && !reg(kMerge2+kMergeMode) && !reg(kCtl1+kMergeActive));
    assert(!reg(kCtl1+kCtlLayerActive) && !reg(kCtl1+kCtlPipeActive) && !reg(kCtl1+kCtlFetchActive));
    assert(reg(kLm5+lmStage(0)+kLmFgSrcSel)==0xc0c0 && !reg(kLm5+kLmOpMode));
    for (unsigned off : {kMerge2+kMergeMode,kDma1+kSrc0Addr,kLm5+kLmOutSize,kIntf0+kIntfConfig2}) {
        badLatch=off;
        assert(!start(uhd) && !active() && !reg(kMerge2+kMergeMode));
    }
    badLatch=0;
    stuckFlush=true;
    assert(!start(uhd) && !active() && !reg(kMerge2+kMergeMode));
    stuckFlush=false;
    stuckFrame=true;
    assert(!start(q240) && !active() && !reg(kMerge2+kMergeMode));
    stuckFrame=false;
    underrunOnEnable=true;
    assert(!start(q200) && !active() && !reg(kMerge2+kMergeMode));
    underrunOnEnable=false;
    unplugOnEnable=true;
    assert(!start(uhd) && !active() && !reg(kMerge2+kMergeMode));
    unplugOnEnable=false;
    connected=true;
    assert(start(q240) && start(hd) && reg(kIntf0+kIntfConfig2)==0x10);
    assert(reg(kDma0+kSrcFormat)==0x236ff && reg(kLm4+lmStage(0)+kLmFgSrcSel)==0xc000);
    assert(!reg(kMerge2+kMergeMode) && reg(kCtl1+kCtlLayerActive)==16 && lastFlush==0x80020c00);
    puts("DP MMIO: QHD 200/240 two-pixel, UHD RGB565 one/two-pixel dual-mixer, ownership, readback, underrun and recovery OK");
    // A narrow raster taller than FHD still runs with a single A page.
    assert(start(mode({154000,1920,160,48,32,1200,35,3,6,true,false})));
    assert(reg(kDma0+kYStride0) == 7680 && !flipTo(B));
    assert(start(hd24));
    latchTime = now + 41000000;
    uint32_t us = 0;
    assert(flipTo(B,&us) && us == 41000);
    stop();
    assert(start(hd) && gFrontPhys == A);
    stuckFlush = true;
    assert(!flipTo(B,&us) && us == 25000 && gFrontPhys == A);
    stop();
    assert(!start(q60) && !active());
    stuckFlush = false;
    stuckFrame = true;
    assert(!start(q60) && !active());
    stuckFrame = false;
    unplugOnEnable = true;
    assert(!start(q60) && !active());
    before = writes;
    assert(!start(q60) && !flipTo(B) && !frameCount() && writes == before && !lock.held);
    puts("DP mock MMIO: FHD 24/60, QHD 60/120/144, layout, timing, latch, timeout and disconnect OK");
}
'''


def main(root):
    soc = root / 'drivers/soc'
    dp = soc / 'dp'
    source = (dp / 'Sm8750DpOut.cpp').read_text()
    begin = source.index('#include "Y700Dp.h"')
    end = source.index('namespace sm8750dpout {', begin)
    source = source[:begin] + STUBS + source[end:]
    begin = source.index('__attribute__((noinline)) uint32_t mmioRd')
    end = source.index('void programDma0(', begin)
    source = source[:begin] + MMIO + source[end:]
    source = source.replace('__asm__ volatile("dsb sy" ::: "memory");', '(void)0;')
    with TemporaryDirectory(prefix='y700-output-') as tmp:
        binary = Path(tmp) / 'test'
        subprocess.run(['xcrun', 'clang++', '-std=c++20', '-O1', '-fsanitize=address,undefined',
                        '-fno-sanitize-recover=all', '-I', dp, '-I', soc / 'display/NativeGopDisplay',
                        '-I', Path(__file__).resolve().parent.parent / 'y700-macos/drivers/common/include',
                        '-I', Path(__file__).resolve().parent.parent / 'y700-macos/drivers/soc/usb/Sm8750Dwc3',
                        '-x', 'c++', '-', '-o', binary], input=source + TESTS, text=True, check=True)
        subprocess.run([binary], check=True)


if __name__ == '__main__':
    main(Path(sys.argv[1]))
