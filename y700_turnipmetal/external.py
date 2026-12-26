# SPDX-License-Identifier: LicenseRef-MITNC-1.0
"""Add bounded, double-buffered UBWC to the generated external driver only."""
from pathlib import Path
import runpy
import os
import shutil
import subprocess as sp
import sys
from display import GOP, HERE, ROOT, band_pool, once, span


def service(s):
    s = once(s, '"Sm8750DpExtFlip"', '"Sm8750DpExtFrame"')
    s = once(s, 'flip ? !erhaidpext::frame(address)', 'flip ? !b || (address && !erhaidpext::frame(address))')
    # The original menu permits a vblank gate on single-buffer rasters.
    # Address zero asks the scanout service to select its own mapped slot.
    s = once(s, 'menu.permit(uint32_t(serial),uint32_t(id),flip)',
             'menu.permit(uint32_t(serial),uint32_t(id),flip && address != 0)')
    return once(s, 'sm8750dpout::flipTo(uint32_t(address),us)',
                'sm8750dpout::present(uint32_t(address),*static_cast<y700frame::Present *>(b))')


def output(s):
    if os.environ.get('Y700_TM03'):
        s = '#define Y700_TM03 1\n#include "Bandwidth.h"\n' + s
        s = once(s, '&& (mmioRd(kIntf0 + kIntfEn) & 1u);', '&& intfEnabled();')
        s = once(s, '|| !(mmioRd(kIntf0 + kIntfEn) & 1u) ||', '|| !intfEnabled() ||')
        s = once(s, '    gTiming=t;   // stop', '''    if (!y700_bw_dp(t.width,t.vTotal,t.refreshHz)) return false;
    gTiming=t;   // stop''')
    s = once(s, '#include "Transport.h"', '#include "Transport.h"\n#include "DpuUbwc.h"')
    s = once(s, 'IODeviceMemory::withRange(kMdp, kMdpBytes)', 'IODeviceMemory::withRange(kMdp-0x1000, kMdpBytes+0x1000)')
    s = once(s, '    gMdp = va;', '    gMdp = va+0x1000;')
    s = once(s, '#include "Encoder.inc"', '''uint32_t mdssRead(uint32_t offset)
{
    const uintptr_t addr = reinterpret_cast<uintptr_t>(gMdp)-0x1000+offset;
    uint32_t value;
    __asm__ volatile("ldr %w0, [%1]\\n\\tdsb ld" : "=r"(value) : "r"(addr) : "memory");
    return value;
}

// Only map after the GOP validated the board layout and sent a tiled frame.
IOMemoryMap *gStores = nullptr;
uint8_t *frameStores()
{
    using namespace erhaidpext;
    if (gStores) return reinterpret_cast<uint8_t *>(gStores->getVirtualAddress());
    auto *mem = IODeviceMemory::withRange(kFramebufferPhys,kMappingBytes);
    if (!mem) return nullptr;
    auto *map = mem->createMappingInTask(kernel_task,0,kIOMapAnywhere | kIOMapWriteCombineCache);
    mem->release();
    if (!map) return nullptr;
    auto *bytes = reinterpret_cast<uint8_t *>(map->getVirtualAddress());
    if (!bytes || map->getLength() < kMappingBytes) {
        map->release();
        return nullptr;
    }
    gStores = map;
    return bytes;
}
void retireStores()
{
    if (!gStores) return;
    // INTF0 stopped. A new mode must never interpret old flags as pixels.
    bzero(frameStores(),erhaidpext::kMappingBytes);
    __asm__ volatile("dsb sy" ::: "memory");
    gStores->release();
    gStores = nullptr;
}

#include "Encoder.inc"''')
    s = once(s, 'bool disarmLocked()', '''bool runningLocked();
#include "Dma.inc"

bool disarmLocked()''')
    s = once(s, '    const bool dual=gTiming.dual;\n    for (unsigned i=0;', '''    const bool dual=gTiming.dual;
    if (gScan.cursor || gScan.nextCursor) {
        for (unsigned i=0; i<(dual?2u:1u); ++i) {
            const uint32_t stage = (i?kLm5:kLm4)+lmStage(1);
            mmioWr(stage+kLmFgSrcSel,kNoSource);
            mmioWr(stage+kLmBlendOp,0);
            mmioWr(stage+kLmConstAlpha,0);
        }
    }
    for (unsigned i=0;''')
    s = once(s, '    gPair.owned=false;\n    gTouched = false;', '''#if defined(Y700_DOCK_SLEEP) || defined(Y700_TM03)
    // In a single-pipe mode as well, retain all mappings until both
    // INTF0 and the CTL1 readback confirm the previous scanout has stopped.
    if (!dual && (mmioRd(kCtl1+kCtlLayerActive) || mmioRd(kCtl1+kCtlPipeActive) ||
                  mmioRd(kCtl1+kCtlFetchActive) || mmioRd(kCtl1+kCtlIntfActive))) {
        note("DP single-pipe release unconfirmed, retaining ownership");
        return false;
    }
#endif
    if (gScan.windows && !y700_dp_windows_retire()) {
        note("DP mapping retirement unconfirmed, retaining ownership");
        return false;
    }
    retireStores();
    gScan = {};
    gPair.owned=false;
    gTouched = false;''')
    if os.environ.get('Y700_TM03'):
        s = once(s, '    retireStores();', '    retireStores();\n    y700_bw_dp(0,0,0);')
    s = once(s, '!gTiming.validFrame(gFrontPhys)', '!validFront()')
    s = once(s, 'constexpr uint32_t kIntfCfgActiveH = 1u << 29, kIntfCfgActiveV = 1u << 30, kIntfCfgProgFetch = 1u << 31;',
             '''constexpr uint32_t kIntfCfgActiveH = 1u << 29, kIntfCfgActiveV = 1u << 30, kIntfCfgProgFetch = 1u << 31;
constexpr uint32_t kFetchLines = 24;
constexpr uint32_t kIntfProgFetch = 0x170u;''')
    s = once(s, '    const uint32_t cfg = (mmioRd(kIntf0 + kIntfConfig) & ~kIntfCfgProgFetch) | kIntfCfgActiveH | kIntfCfgActiveV;',
             '''    const uint32_t above = t.vSync + vbp;
    const uint32_t missing = above < kFetchLines ? kFetchLines - above : 0u;
    const uint32_t early = missing < vfp ? missing : vfp;
    if (early) mmioWr(kIntf0 + kIntfProgFetch, (t.vTotal - early) * t.hTotal + 1u);
    const uint32_t cfg = (mmioRd(kIntf0 + kIntfConfig) & ~kIntfCfgProgFetch) |
                         kIntfCfgActiveH | kIntfCfgActiveV | (early ? kIntfCfgProgFetch : 0u);''')
    # The upstream hardware-verified UHD path uses two mixers at one pixel
    # per clock. The I baseline keeps its original 4K timing; only the
    # TurnipMetal external driver gets this decoupling from RGB565 storage.
    s = once(s, 'constexpr uint32_t config2(bool dual) { return kIntfCfg2DataHctl | (dual ? kIntfWide : 0); }',
             '''constexpr uint32_t config2(bool wide) {
    return kIntfCfg2DataHctl | (wide ? kIntfWide : 0);
}
constexpr uint32_t config2(const IntfTiming &t) { return config2(t.wide); }''')
    s = once(s, '    return a.width == b.width && a.height == b.height && a.wireHz == b.wireHz &&\n'
                '           a.dual == b.dual && a.hTotal == b.hTotal && a.hSync == b.hSync && a.hbp == b.hbp && a.hfp == b.hfp &&',
             '    return a.width == b.width && a.height == b.height && a.wireHz == b.wireHz &&\n'
             '           a.wide == b.wide && a.dual == b.dual && a.hTotal == b.hTotal && a.hSync == b.hSync && a.hbp == b.hbp && a.hfp == b.hfp &&')
    s = once(s, '    const uint32_t dataHctl = ((hStart + t.laneWidth() - 1u) << 16) | hStart;   // data window = active width',
             '    const uint32_t dataHctl = ((hStart + t.intfWidth() - 1u) << 16) | hStart;   // data window = active width')
    s = once(s, '    mmioWr(kIntf0 + kIntfConfig2, gPair.owned ? kDscConfig : config2(t.dual));',
             '    mmioWr(kIntf0 + kIntfConfig2, gPair.owned ? kDscConfig : config2(t));')
    s = once(s, '         mmioRd(kIntf0+kIntfConfig2)!=config2(true))) return false;',
             '         mmioRd(kIntf0+kIntfConfig2)!=config2(t))) return false;')
    s = once(s, '         (hEnd << 16) | hStart, compressed ? kDscWindow : ((hStart+t.laneWidth()-1u)<<16)|hStart,\n'
                '         compressed ? kDscConfig : config2(t.dual), t.polarity,\n'
                '         compressed ? "2ppc/DSC4+5" : t.dual ? "2ppc/LM4+5" : "opd-legacy");',
             '         (hEnd << 16) | hStart, compressed ? kDscWindow : ((hStart+t.intfWidth()-1u)<<16)|hStart,\n'
             '         compressed ? kDscConfig : config2(t), t.polarity,\n'
             '         compressed ? "2ppc/DSC4+5" : t.wide ? "2ppc/LM4+5" : t.dual ? "1ppc/LM4+5" : "opd-legacy");')
    return span(s, '// fix6 double buffer: stage DMA0', '// fix6 single-buffer mitigation:', '''bool present(uint32_t addr, y700frame::Present &request)
{
    if (!gLock) return false;
    IOLockLock(gLock);
    const bool ok = presentLocked(addr,request);
    IOLockUnlock(gLock);
    return ok;
}

''')


def display(s):
    # I already moved its work array off the kernel stack. Replace the
    # matching allocation and free only in this final TurnipMetal stage.
    work = '    auto *works = static_cast<BandWork *>(IOMalloc(16 * sizeof(BandWork)));'
    s = band_pool(s, work, '''    constexpr unsigned rectangles = sizeof(plan.rect) / sizeof(plan.rect[0]);
    BandWork blank[rectangles]{};
    BandResult blankResult[rectangles]{};
    auto *works = blank;
    auto *results = blankResult;
    if (!haveBase) {
        // No retained base can repaint these pixels. Run one slice per
        // rectangle inline, sharing the copy thread's rows in sequence.
        workerCount = 1;
        for (unsigned i = 0; i < plan.count; ++i) {
            blank[i].scratch = fRow;
            blank[i].line = fLine;
            blank[i].overlayScratch = fOverlayRow;
        }
    } else {
        auto *bands = reserveBands(plan, workerCount, scaled ? baseRows.width : 0);
        if (!bands) {
            // A retime, static frame or cursor move may have no later swap.
            if (!job.refresh && job.kind == Job::kFull) fPanel.current = false;
            __atomic_store_n(&fUnfinished, job.base != nullptr, __ATOMIC_RELEASE);
            return true;
        }
        works = bands->works;
        results = bands->results;
    }
''')
    s = once(s, 'IOLock *bandLock = bandCount > 1 ?', 'IOLock *bandLock = haveBase && bandCount > 1 ?')
    s = once(s, '    IOFree(works, 16 * sizeof(BandWork));\n', '')
    s = once(s, '#include "Frame.h"', '#include "Frame.h"\n#include "DpFrame.h"')
    s = s.replace('Sm8750DpExtFlip', 'Sm8750DpExtFrame')
    s = once(s, '    bool extFlipPresent();', '''    bool fExtTiled = false;
    y700frame::Present fExtPending{};
    bool extFrameActive(uint32_t,uint32_t) const;
    uint32_t fExtDirect = 0;
    bool extFlipPresent(y700frame::Present, bool *retryCopy = nullptr);
    bool extCompressed(IOSurface *, IOSurface *, const gopcompose::Overlay &, Rect);''')
    s = once(s, '    fExtBack = 1;\n    fExtFlipStreak = 0;', '''    fExtBack = 1;
    fExtTiled = false;
    fExtPending = {};
    PE_parse_boot_argn("ydu", &fExtDirect, sizeof(fExtDirect));
    setProperty("ext-ubwc-direct", 0ULL, 32);
    setProperty("ext-ubwc-frame-bytes", 0ULL, 64);
    setProperty("ext-ubwc-pool-bytes", 0ULL, 64);
    setProperty("ext-ubwc-fault", 0ULL, 32);
    setProperty("ext-ubwc-active", 0ULL, 32);
    setProperty("ext-ubwc-iova", 0ULL, 32);
    fExtFlipStreak = 0;''')
    s = span(s, "// Sm8750Dp's \"Sm8750DpExtFrame\"", '// On the work loop: a job swaps wait for')
    s = once(s, 'void NativeGopDisplay::stopCopies()', '#include "ExtPresent.inc"\n\nvoid NativeGopDisplay::stopCopies()')
    s = once(s, '    // Damage (§5c):', '''    if (fExtPending.poll && !extFlipPresent(fExtPending)) {
        __atomic_store_n(&fUnfinished, true, __ATOMIC_RELEASE);
        return;
    }
    if (base && y700Image(base).tiled()) {
        const bool shown = covered && !scaled && extCompressed(base,cursor,o,onPanel);
        fLinearContent = 0;
        fPanel = {};  // no CPU-readable composition, even for a cursor-only update
        __atomic_store_n(&fUnfinished, !shown, __ATOMIC_RELEASE);
        return;
    }
    // Damage (§5c):''')
    s = once(s, '    if (externalDoubleActive() && copied &&',
             '    if ((externalDoubleActive() || fExtTiled) && copied &&')
    s = once(s, '        if (!extFlipPresent() && forced) {', '''        if (!extFlipPresent({width,height})) {
            fPanel.current = false;
            fLinearContent = 0;''')
    s = once(s, '    if (!fScanoutTarget || !y700copy::scanoutFits', '''    if (fExtPending.poll || (fExtTiled && (!plan.full ||
        (fScanoutTarget == fScanout && !y700window::supported(uint32_t(fVideo.v_width),uint32_t(fVideo.v_height)))))) return true;
    if (!fScanoutTarget || !y700copy::scanoutFits''')
    s = once(s, '    if (!map) {\n        memory->complete();', '''    if (!map || map->getLength() < memory->getLength()) {
        OSSafeReleaseNULL(map);
        memory->complete();''')
    return s


def prepare(work):
    dp = work/'drivers/soc/dp'
    fn = dp/'Sm8750DpOut.h'
    s = once(fn.read_text(), '#include <stdint.h>', '#include <stdint.h>\n#include "DpFrame.h"')
    fn.write_text(span(s, '// Double buffer (fix6)', '// Single-buffer mitigation',
                       'bool present(uint32_t addr, y700frame::Present &request);\n\n'))
    # Keep the I baseline's DP sources byte-for-byte intact. These copies
    # are used only for the TurnipMetal external driver built in this tree.
    for source, target in (
        (HERE/'DpExtTm03.h', work/GOP.parent/'DpExt.h'),
        (HERE/'SplitPlanTm03.h', dp/'SplitPlan.h'),
        (HERE/'DpOutputPolicyTm03.h', dp/'Y700Dp.h'),
        (HERE/'DpOutputPolicyTm03.h', dp/'Y700Dp.h'),
    ):
        shutil.copyfile(source, target)
    for path, rewrite in [(dp/'Sm8750DpOut.cpp',output), (dp/'Sm8750Dp.cpp',service), (work/GOP,display)]:
        path.write_text(rewrite(path.read_text()))


def test(work):
    dp = work/'drivers/soc/dp'
    fixture = runpy.run_path(str(ROOT/'y700_dp/output_test.py'))
    stubs = fixture['STUBS'] + '''
#include <cstring>
#include <vector>
#include "DpuUbwc.h"
#include "Transport.h"
#include "GopCompose.h"
'''
    body = (dp/'Sm8750DpOut.cpp').read_text()
    tm03 = '#define Y700_TM03 1' in body
    assert tm03 == bool(os.environ.get('Y700_TM03'))
    body = body[body.index('namespace sm8750dpout {'):]
    # The normal fixture reserves DMA1 for wide modes. In this experiment
    # a single-mixer mode can use DMA1 for a cursor. LM5 stays forbidden.
    mmio = once(fixture['MMIO'], 'assert(gTiming.dual);',
                'assert(gTiming.dual || ((gTiming.doubleFrame() || gTiming.width==2560) && off/4096 == kDma1/4096));')
    mmio = 'bool dscGranted = false;\n' + once(mmio, 'assert(secondary ||',
             'assert((dscGranted && off/4096 == 0x82) || (gTiming.dual && off/4096 == 0x28) || secondary ||')
    mmio = 'uint32_t stuckActive = UINT32_MAX;\n' + once(mmio, '    if (!(stuckMerge',
             '    if (off == stuckActive && !v) return;\n    if (!(stuckMerge')
    mmio = once(mmio, '    ++writes;', '''    ++writes;
    if ((off == kDma0+kUbwcError || off == kDma1+kUbwcError) && (v & (1u<<31))) v = 0;''')
    mmio = once(mmio, '    ++writes;', '''    ++writes;
    if (off == kDma0+kSrc0Addr || off == kDma1+kSrc0Addr)
        lastSrc0Order[off == kDma1+kSrc0Addr] = writes;
    if (off == kDma0+kSrcFormat || off == kDma1+kSrcFormat) {
        const int pipe = off == kDma1+kSrcFormat;
        ++formatWrites[pipe];
        if (v & sm8750dpu::ubwc::kFormatFrameUbwc) ++ubwcFormatWrites[pipe];
        lastFormatOrder[pipe] = writes;
    }''')
    mmio = 'static unsigned formatWrites[2], ubwcFormatWrites[2], lastSrc0Order[2], lastFormatOrder[2];\n' + mmio
    mmio += '''
bool layoutReady = true, mapped = false;
std::vector<uint8_t> slots(erhaidpext::kMappingBytes+32,0xa5);
uint8_t *frameStores() { mapped = true; return slots.data()+16; }
void retireStores() {
    if (mapped) memset(slots.data()+16,0,erhaidpext::kMappingBytes);
    mapped = false;
}
uint32_t mdssRead(uint32_t off) {
    for (auto w : sm8750dpu::ubwc::kMdssWords)
        if (w.offset == off) return layoutReady ? w.value : 0;
    assert(false);
    return 0;
}
'''
    body = span(body, '__attribute__((noinline)) uint32_t mmioRd', '#include "Encoder.inc"', mmio)
    if tm03:
        body = once(body, '    if (badLatch && off == badLatch', '''    if (badLatch==kIntf0+kIntfEn && off==badLatch && reg(off)) return UINT32_MAX;
    if (badLatch && off == badLatch''')
        stubs += '''
#define Y700_TM03 1
static bool rejectBw;
static unsigned bwWidth, bwHz, bwCalls;
extern "C" bool y700_bw_dp(uint32_t width, uint32_t vt, uint32_t hz) {
    assert((!width && !vt && !hz) || (width && vt && hz));
    ++bwCalls;
    if (width && rejectBw) return false;
    bwWidth=width; bwHz=hz;
    return true;
}
'''
    (work/'dp_model.inc').write_text(stubs+body)
    common = ROOT/'y700-macos/drivers'
    flags = ['-std=c++20', '-O1', '-fsanitize=address,undefined', '-fno-sanitize-recover=all',
             '-DY700_TURNIP_DP', '-I', HERE, '-I', dp, '-I', (work/GOP).parent, '-I', work,
             '-I', common/'common/include', '-I', common/'soc/usb/Sm8750Dwc3',
             '-I', ROOT/'y700_usb3/coexist', '-I', ROOT/'y700_usb3', '-I', ROOT/'y700_usb3/dp_audio',
             '-I', ROOT/'y700_dp']
    sp.run(['/usr/bin/clang++', *flags, '-Wall', '-Wextra', '-Werror',
            '-I', common/'common/policy/Sm8750Policy', ROOT/'y700_dp/test_dock_sleep.cpp',
            '-o', work/'test_dock_sleep'], check=True)
    sp.run([work/'test_dock_sleep'], check=True)
    # The generated bridge in the main tree includes the DSC overlay. Build
    # a separate clean DP tree for the controller model, then overlay only
    # the TurnipMetal headers so the I baseline's own test stays unchanged.
    wide = work/'wide-check'
    wide.mkdir()
    sp.run([sys.executable, '-B', ROOT/'y700_dp/prepare.py', wide], check=True)
    shutil.copyfile(HERE/'DpExtTm03.h', wide/GOP.parent/'DpExt.h')
    shutil.copyfile(HERE/'DpOutputPolicyTm03.h', wide/'drivers/soc/dp/Y700Dp.h')
    shutil.copyfile(HERE/'SplitPlanTm03.h', wide/'drivers/soc/dp/SplitPlan.h')
    sp.run([sys.executable, '-B', ROOT/'y700_dp/test_wide.py', wide],
           env=dict(os.environ, Y700_TM03='1'), check=True)
    for variant in ([], ['-DY700_DOCK_SLEEP']):
        sp.run(['/usr/bin/clang++', *flags, *variant, HERE/'test_external.cpp', '-o', work/'test_dp'], check=True)
        sp.run([work/'test_dp'], check=True)


if __name__ == '__main__':
    work = Path(sys.argv[1])
    prepare(work)
    test(work)
