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
#include "DpExt.h"
#include "Sm8750DpOut.h"

struct IOMemoryMap {};
struct IOLock { bool held = false; };
static IOLock lock;
static IOLock *IOLockAlloc() { return &lock; }
static void IOLockLock(IOLock *p) { assert(!p->held); p->held = true; }
static void IOLockUnlock(IOLock *p) { assert(p->held); p->held = false; }
static void IOLog(const char *, ...) {}
static bool connected = true;
static int y700_dp_current() { return connected; }
static uint64_t now;
static uint64_t mach_absolute_time() { return now; }
static void absolutetime_to_nanoseconds(uint64_t x, uint64_t *out) { *out = x; }
static void IODelay(unsigned us) { now += us * 1000ull; }
static void IOSleep(unsigned ms) { IODelay(ms * 1000u); }
'''

MMIO = r'''
uint32_t regs[kMdpBytes/4];
bool stuckStop, stuckFlush, stuckFrame, unplugOnEnable;
uint64_t latchTime, boundaryTime;
unsigned writes, starts;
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
    return reg(off);
}
void mmioWr(uint32_t off, uint32_t v) {
    assert(lock.held);
    assert(off == kTopIntrClear || off/4096 == kIntf0/4096 || off/4096 == kCtl1/4096 ||
           off/4096 == kDma0/4096 || off/4096 == kLm4/4096);
    ++writes;
    reg(off) = v;
    if (off == kIntf0+kIntfEn) {
        if (v || !stuckStop) reg(kIntf0+kIntfStatus) = v;
        if (v) { ++starts; if (unplugOnEnable) connected = false; }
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
    assert(start(hd) && active() && frameCount());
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
    assert(!start(mode({594000,3840,560,176,88,2160,90,8,10,true,true})));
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
                        '-x', 'c++', '-', '-o', binary], input=source + TESTS, text=True, check=True)
        subprocess.run([binary], check=True)


if __name__ == '__main__':
    main(Path(sys.argv[1]))
