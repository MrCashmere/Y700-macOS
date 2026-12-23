# SPDX-License-Identifier: LicenseRef-MITNC-1.0
"""Adapt the Y700 scanout path after prepare.out applies its ownership checks."""


def dynamic_output(s):
    def once(old, new):
        nonlocal s
        if s.count(old) != 1:
            raise ValueError(f"unexpected DP output source near {old!r}")
        s = s.replace(old, new)

    def span(start, end, new=""):
        i = s.index(start)
        once(s[i:s.index(end, i + len(start))], new)

    span('constexpr uint32_t kFbStride', 'constexpr uint32_t kFbAddr32')
    once('#include "Sm8750DpOut.h"', '#include "Sm8750DpOut.h"\n#include "SplitPlan.h"')
    span('struct IntfTiming {', 'IOLock *gLock', '''using IntfTiming = y700dp::split::Scanout;
bool makeTiming(const sm8750dp::DpExternalTiming &timing, IntfTiming &out)
{
    return y700dp::supports(timing) && out.configure(y700dp::entry(timing,0));
}

// SM8750 DPU 12.0, see DpuHw.h and msm catalog/dpu_12_0_sm8750.h:
// DMA0/1 feed LM4/5, PP4/5 share MERGE_3D_2, PP4 feeds the SST mux.
// dpu_encoder_phys.h + dpu_hw_merge3d.c: solo dual-LM H_ROW_INT,
// enable bit 0, interleave index 1 in bits 2:1. No DSC or TOP changes.
constexpr uint32_t kDma1=0x26000, kLm5=kLm4+kLmStride;
constexpr uint32_t kMerge2=0x50000, kMergeMode=4, kHorizontal=3;
constexpr uint32_t kMergeActive=0xe4, kMergeFlush=0x100, kMerge2Bit=1u<<2;
constexpr uint32_t kDma1FlushBit=1u<<12, kLm5FlushBit=1u<<20, kMergeFlushBit=1u<<23;
constexpr uint32_t kIntfWide=1u;
// Linear DRM_FORMAT_RGB565, mdp_format.c, mdp_common.xml and dpu_hw_sspp.c:
// tight, 3 elements, 2 bytes, no alpha. G=6 (code 2), R/B=5 (code 1).
constexpr uint32_t kFormat565=(1u<<17)|(2u<<12)|(1u<<9)|(1u<<4)|(1u<<2)|2u;
constexpr uint32_t kUnpack565=0x00020001; // B,G,R from LSB to MSB
constexpr uint32_t pipes(bool dual) { return dual ? 3u : kDma0ActiveBit; }
constexpr uint32_t layers(bool dual) { return dual ? 0x30u : kLm4ActiveBit; }
constexpr uint32_t dmaFlush(bool dual) { return kDma0FlushBit | (dual ? kDma1FlushBit : 0); }
constexpr uint32_t fullFlush(bool dual) {
    return kFlushMask | (dual ? kDma1FlushBit | kLm5FlushBit | kMergeFlushBit : 0);
}
constexpr uint32_t config2(bool dual) { return kIntfCfg2DataHctl | (dual ? kIntfWide : 0); }

''')
    once('return a.hTotal == b.hTotal', '''return a.width == b.width && a.height == b.height && a.wireHz == b.wireHz &&
           a.dual == b.dual && a.hTotal == b.hTotal''')
    for fn,block,stop in [('programDma0','kDma0','// LM4:'),('programLm4','kLm4','// INTF0 timing')]:
        start=s.index(f'void {fn}()')
        body=s[start:s.index(stop,start)]
        repl=body.replace(f'void {fn}()',f'void {fn}(const IntfTiming &t, uint32_t base)').replace(block+' +','base +')
        once(body,repl)
        once(f'    {fn}();',f'    {fn}(t,{block});')
    for old, new, count in [('kSize', 't.size()', 4), ('kFbStride', 't.stride()', 2),
                            ('kActiveW', 't.width', 4), ('kActiveH', 't.height', 4)]:
        if s.count(old) != count:
            raise ValueError(f"unexpected DP output geometry references to {old}")
        s = s.replace(old, new)

    once('    mmioWr(base + kSrcFormat, kFormatBgra);',
         '    mmioWr(base + kSrcFormat, t.packed() ? kFormat565 : kFormatBgra);')
    once('    mmioWr(base + kUnpack, kUnpackBgra);',
         '    mmioWr(base + kUnpack, t.packed() ? kUnpack565 : kUnpackBgra);')
    for xy in ('kSrcXy','kOutXy'):
        once(f'mmioWr(base + {xy}, 0);', f'mmioWr(base + {xy}, base==kDma1 ? t.laneWidth() : 0);')
    once('// DMA0: single rect, full-frame BGRA, no scaling, no UBWC.',
         '// One unscaled linear rect per DMA. Source X and output X are frame-relative.')
    once('// LM4: one stage (0) with DMA0 only; all other stages no source.',
         '// Source split names both DMA pipes in both mixers at the same stage.')
    span('    mmioWr(base + kLmOpMode,', '    mmioWr(base + kLmOutSize,', '''    const uint32_t left=mmioRd(base+kLmOpMode) & ~(1u<<31);
    mmioWr(base+kLmOpMode, left | (base==kLm5 ? 1u<<31 : 0));
''')
    once('kLmFgSrcSel, kStage0Source);','kLmFgSrcSel, t.dual ? 0x0100u : kStage0Source);')
    once(' (see kDpLegacyOtdLayout)', '')
    # busTiming has already folded both porches for two pixels/clock.
    for field in ('hbp','hfp','vbp','vfp'):
        old=f'kDpLegacyOtdLayout ? t.{field} : ' + ('0u' if field[1]=='f' else f't.{field} + t.{field[0]}fp')
        if s.count(old)!=2: raise ValueError(old)
        s=s.replace(old,f't.{field}')
    if s.count('hStart + t.width - 1u')!=2: raise ValueError("data window")
    s=s.replace('hStart + t.width - 1u','hStart + t.laneWidth() - 1u')
    once('kIntfConfig2, kDpConfig2);','kIntfConfig2, config2(t.dual));')
    once('void programCtl1()', 'void programCtl1(bool dual)')
    for reg,args in [('kCtlPipeActive','kDma0ActiveBit'),('kCtlFetchActive','kDma0ActiveBit'),
                     ('kCtlLayerActive','kLm4ActiveBit')]:
        once(f'{reg}, {args});',f'{reg}, {"layers" if "Layer" in reg else "pipes"}(dual));')
    once('    programCtl1();', '''    if (t.dual) {
        programDma0(t,kDma1);
        programLm4(t,kLm5);
        mmioWr(kMerge2+kMergeMode,kHorizontal);
        mmioWr(kCtl1+kMergeActive,kMerge2Bit);
    }
    programCtl1(t.dual);''')
    # Only CTL1 is writable. Reject active writeback/DSC or a stale merge
    # on this CTL, plus any other CTL using a requested source or mixer.
    span('    // CTL0 uses VIG0/1', '    gTouched = true;', '''    if (!available(t.dual) || !y700_dp_current()) {
        note("REFUSED: external DPU resources busy, split=%u",unsigned(t.dual));
        return false;
    }
    gTiming=t;   // stop must know which blocks to release even on failed latch
    if (t.dual && (mmioRd(kTopIntrStatus)&kIntrIntf0Underrun))
        mmioWr(kTopIntrClear,kIntrIntf0Underrun);
''')
    once('// Stop only what this driver owns: INTF0 off, CTL1 active bits cleared, LM4 stage 0 source removed.', '''bool available(bool dual)
{
    // Keep the original single-pixel path independent of unused blocks.
    // These extra active registers are from Sm8750Dpu/DpuHw.h.
    if (dual && (mmioRd(kCtl1+kMergeActive) || mmioRd(kCtl1+0xe8) || // DSC
        mmioRd(kCtl1+0xec) || mmioRd(kCtl1+0xf0) ||         // WB/CWB
        mmioRd(kCtl1+0xf8) || mmioRd(kCtl1+kCtlIntfMaster) || // CDM
        mmioRd(kMerge2+kMergeMode) || mmioRd(kMerge2))) return false;
    for (unsigned i=0; i<6; ++i) {
        if (i==kCtlIdx) continue;
        const uint32_t b=kCtlBase+i*kCtlStride;
        if ((mmioRd(b+kCtlLayerActive)&layers(dual)) ||
            (mmioRd(b+kCtlIntfActive)&kIntf0ActiveBit) ||
            (dual && (mmioRd(b+kMergeActive)&kMerge2Bit)) ||
            ((mmioRd(b+kCtlPipeActive)|mmioRd(b+kCtlFetchActive))&pipes(dual))) return false;
    }
    if (dual) {
        // INTF1/2 (panel) and INTF3 (MST) cannot tap PP4 or PP5.
        for (unsigned i=1; i<4; ++i) {
            const uint32_t b=kIntfBase+i*kIntfStride;
            const uint32_t en=mmioRd(b+kIntfEn), st=mmioRd(b+kIntfStatus);
            if (en==UINT32_MAX || st==UINT32_MAX) return false;
            if (!((en|st)&1u)) continue;
            const uint32_t mux=mmioRd(b+kIntfMux);
            if (mux==UINT32_MAX || (mux&0xeu)==4u) return false;
        }
    }
    return true;
}

bool splitLatched(const IntfTiming &t)
{
    if (!t.dual) return true;
    if (mmioRd(kCtl1+kMergeActive)!=kMerge2Bit || mmioRd(kMerge2+kMergeMode)!=kHorizontal ||
        mmioRd(kCtl1+kCtlPipeActive)!=pipes(true) || mmioRd(kCtl1+kCtlFetchActive)!=pipes(true) ||
        mmioRd(kCtl1+kCtlLayerActive)!=layers(true) || mmioRd(kCtl1+kCtlIntfActive)!=kIntf0ActiveBit ||
        mmioRd(kIntf0+kIntfConfig2)!=config2(true) || (mmioRd(kIntf0+kIntfMux)&15u)!=kLmIdx)
        return false;
    for (unsigned i=0; i<2; ++i) {
        const uint32_t dma=i?kDma1:kDma0, lm=i?kLm5:kLm4;
        if (mmioRd(dma+kSrc0Addr)!=gFrontPhys || mmioRd(dma+kYStride0)!=t.stride() ||
            mmioRd(dma+kSrcFormat)!=(t.packed()?kFormat565:kFormatBgra) ||
            mmioRd(dma+kSrcSize)!=t.size() || mmioRd(dma+kOutXy)!=i*t.laneWidth() ||
            mmioRd(lm+kLmOutSize)!=t.size() || mmioRd(lm+lmStage(0)+kLmFgSrcSel)!=0x0100u ||
            (mmioRd(lm+kLmOpMode)>>31)!=i) return false;
    }
    return true;
}

// Stop only what this driver owns. Do not release either half before INTF0 stops.''')
    span('    const uint32_t s0 = kLm4 + lmStage(0);','    for (unsigned i = 0; i < 200;', '''    const bool dual=gTiming.dual;
    for (unsigned i=0; i<(dual?2u:1u); ++i) {
        const uint32_t s0=(i?kLm5:kLm4)+lmStage(0);
        mmioWr(s0+kLmFgSrcSel,kNoSource);
        mmioWr(s0+kLmBlendOp,0);
        mmioWr(s0+kLmConstAlpha,0);
    }
    if (dual) {
        mmioWr(kLm5+kLmOpMode,mmioRd(kLm5+kLmOpMode)&~(1u<<31));
        mmioWr(kCtl1+kMergeActive,0);
        mmioWr(kMerge2+kMergeMode,0);
        mmioWr(kCtl1+kMergeFlush,kMerge2Bit);
    }
    mmioWr(kCtl1+kCtlIntfFlush,kIntf0ActiveBit);
    mmioWr(kCtl1+kCtlFlush,fullFlush(dual));
''')
    once('kCtlFlush) & kFlushMask) == 0) break;', 'kCtlFlush) & fullFlush(dual)) == 0) break;')
    once('    mmioWr(kCtl1 + kCtlIntfFlush, kIntf0ActiveBit);', '''    if (t.dual) mmioWr(kCtl1+kMergeFlush,kMerge2Bit);
    mmioWr(kCtl1 + kCtlIntfFlush, kIntf0ActiveBit);''')
    once('kCtlFlush, kFlushMask);','kCtlFlush, fullFlush(t.dual));')
    once('kCtlFlush) & kFlushMask) == 0u)', 'kCtlFlush) & fullFlush(t.dual)) == 0u)')
    once('BGRA stride=%u;', '%s stride=%u;')
    once(') % 100u, t.stride(),', ') % 100u, t.packed()?"RGB565":"BGRA", t.stride(),')
    once('kDpConfig2, t.polarity,', 'config2(t.dual), t.polarity,')
    once('kDpLegacyOtdLayout ? "opd-legacy" : "dp-bottom-right"', 't.dual ? "2ppc/LM4+5" : "opd-legacy"')
    s=s.replace('t.pixelHz / ', 't.wireHz / ')

    # Keep the previous address and ownership on disable timeout. A later stop
    # can retry, but a stale resetFront or flip cannot authorize reuse of B.
    once('void disarmLocked()\n{', '''bool disarmLocked()
{
    gStarted = false;''')
    once('    mmioWr(kCtl1 + kCtlIntfActive, 0);', '''    if ((st & 1u) || (mmioRd(kIntf0 + kIntfEn) & 1u)) {
        note("INTF0 disable timed out (status=0x%08x); keeping previous layout", st);
        return false;
    }
    mmioWr(kCtl1 + kCtlIntfActive, 0);''')
    span('    if (st & 1u) note(', '    // Refuse a CTL1/INTF0', '''    if (dual && (mmioRd(kCtl1+kMergeActive) || mmioRd(kMerge2+kMergeMode) ||
                 mmioRd(kCtl1+kCtlLayerActive) || mmioRd(kCtl1+kCtlPipeActive) ||
                 mmioRd(kCtl1+kCtlFetchActive) || mmioRd(kCtl1+kCtlIntfActive))) {
        note("split release unconfirmed; retaining scanout ownership");
        return false;
    }
    gTouched = false;
    gTiming = {};
    gFrontPhys = kFbAddr32;
    return true;
}

bool runningLocked()
{
    if (!gStarted || !gTouched || !gMdp || !gTiming.validFrame(gFrontPhys) || !y700_dp_current())
        return false;
    const uint32_t status = mmioRd(kIntf0 + kIntfStatus);
    return status != 0xffffffffu && (status & 1u) && (mmioRd(kIntf0 + kIntfEn) & 1u);
}

bool startLocked(const IntfTiming &t)
{
    if (!y700_dp_current() || !ensureMappedLocked()) return false;
    if (gTouched) {
        if (sameTiming(gTiming, t) && runningLocked()) return true;
        if (!disarmLocked()) return false;
    }
    if (gFrontPhys != kFbAddr32 || !t.validFrame(gFrontPhys)) return false;

''')
    # A counter reset on enable can look like a frame advance. Require a
    # new sample after CTL latched, and reject an inaccessible register bank.
    once('    const uint32_t frames0 = mmioRd(kIntf0 + kIntfFrameCount);\n', '')
    once('    bool running = false;', '''    const uint32_t frames0 = mmioRd(kIntf0 + kIntfFrameCount);
    bool running = false;''')
    once('i < 1000; ++i) {             // up to 100 ms for engine', 'flushed && i < 1000; ++i) {  // up to 100 ms for engine')
    once('if ((status & 1u) && frames1 != frames0)', '''if (status != 0xffffffffu && (status & 1u) && frames0 != UINT32_MAX && frames1 != UINT32_MAX && frames1-frames0 >= (t.dual?2u:1u) && frames1-frames0<0x80000000u)''')
    once('if (!flushed || !running) {', '''if (!flushed || !running || (t.dual && underrun) || !splitLatched(t) || !(mmioRd(kIntf0 + kIntfEn) & 1u) || !y700_dp_current()) {''')
    once('''        disarmLocked();
        gTouched = false;
        gStarted = false;
        return false;''', '''        disarmLocked();
        return false;''')
    span('    IntfTiming t;\n    if (!makeTiming', '    if (!gLock) {')
    once('    const bool ok = startLocked(t);', '''    IntfTiming t{};
    const bool ok = makeTiming(timing, t) && startLocked(t);''')
    span('        note("stopping external pipeline', '// fix6 double buffer:', '''        disarmLocked();
    }
    IOLockUnlock(gLock);
}

void resetFront()
{
    if (!gLock) return;
    IOLockLock(gLock);
    if (!gTouched && !gStarted) gFrontPhys = kFbAddr32;
    IOLockUnlock(gLock);
}

bool active()
{
    if (!gLock) return false;
    IOLockLock(gLock);
    // A failed disable must block retiming even if the lease was revoked.
    const bool on = gTouched;
    IOLockUnlock(gLock);
    return on;
}

''')
    span('    if (gStarted && gMdp && gTouched && erhaidpext::frame', '        __asm__ volatile("dsb sy"', '''    if (runningLocked() && gTiming.doubleFrame() && gTiming.validFrame(fbPhys) &&
        !(mmioRd(kCtl1 + kCtlFlush) & kDma0FlushBit)) {
''')
    span('        for (unsigned i = 0; i < 1250;', '        uint64_t ns = 0;', '''        const uint64_t limitNs = uint64_t(gTiming.waitLimitUs()) * 1000u;
        for (unsigned i = 0; i < 2500; ++i) {
            if ((mmioRd(kCtl1 + kCtlFlush) & kDma0FlushBit) == 0u) {
                gFrontPhys = fbPhys;
                ok = runningLocked();
                break;
            }
            uint64_t elapsed = 0;
            absolutetime_to_nanoseconds(mach_absolute_time() - t0, &elapsed);
            if (elapsed >= limitNs) break;
            if (elapsed + 2000000ull < limitNs) IOSleep(1);
            else IODelay(20);
        }
''')
    span('        if (ok) gFrontPhys = fbPhys;', '                      fbPhys, us,', '''        if (!ok) note("flipTo 0x%08x: latch unconfirmed in %u us (flush=0x%08x, intf0 status=0x%x)",
''')
    span('    if (gStarted && gMdp && gTouched && (mmioRd', '        uint64_t ns = 0;', '''    if (leadUs && runningLocked() && !gTiming.doubleFrame()) {
        if (leadUs > 2000u) leadUs = 2000u;
        const uint64_t leadNs = uint64_t(leadUs) * 1000u;
        const uint64_t limitNs = uint64_t(gTiming.waitLimitUs()) * 1000u;
        const uint64_t t0 = mach_absolute_time();
        for (unsigned i = 0; i < 2500; ++i) {
            uint64_t elapsed = 0;
            absolutetime_to_nanoseconds(mach_absolute_time() - t0, &elapsed);
            if (elapsed >= limitNs) break;
            const uint32_t line = mmioRd(kIntf0 + kIntfLineCount) & 0xffffu;
            if (line >= gTiming.vTotal) break;
            const uint64_t pixels = uint64_t(gTiming.vTotal - line) * gTiming.hTotal;
            const uint64_t remainNs = pixels * 1000000000ull / gTiming.pixelHz;
            if (remainNs <= leadNs) {
                ok = runningLocked();
                break;
            }
            if (remainNs > leadNs + 2000000ull && elapsed + 2000000ull < limitNs) IOSleep(1);
            else IODelay(20);
        }
''')
    once('(gMdp && gStarted) ? mmioRd', 'runningLocked() ? mmioRd')
    once('        mmioWr(kCtl1 + kCtlFlush, kDma0FlushBit);','''        if (gTiming.dual) mmioWr(kDma1 + kSrc0Addr, fbPhys);
        mmioWr(kCtl1 + kCtlFlush, dmaFlush(gTiming.dual));''')
    s=s.replace('kCtlFlush) & kDma0FlushBit','kCtlFlush) & dmaFlush(gTiming.dual)')
    return s
