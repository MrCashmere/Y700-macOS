# SPDX-License-Identifier: LicenseRef-MITNC-1.0
"""Prepare I display sources against the v0.15 GPU frame and surface contracts."""
from pathlib import Path
import os
import re
import subprocess as sp
import sys

HERE = Path(__file__).resolve().parent
ROOT = HERE.parent
sys.path.insert(0, str(ROOT))
from y700_ci import elden

GOP = Path("drivers/soc/display/NativeGopDisplay/NativeGopDisplay.cpp")


def board_header(out):
    generator = ROOT/'y700-macos/drivers/soc/display/dpu/board-header.py'
    sp.run([sys.executable, '-B', generator, elden.panel(out), out/'ErhaiDpuBoard.h'], check=True)


def once(s, old, new):
    if s.count(old) != 1:
        raise ValueError(f"unexpected GOP source at {old!r}")
    return s.replace(old, new)


def span(s, start, end, replacement=""):
    i = s.index(start)
    j = s.index(end, i + len(start))
    return once(s, s[i:j], replacement)


def adapt(s, declarations):
    if os.environ.get('Y700_TM03'):
        s = '#define Y700_TM03 1\n' + s
    s = once(s, '#include "DisplayHold.h"', '#include "Frame.h"')
    s = once(s, 'uint64_t ioSurfacePlaneHeight(', declarations + 'uint64_t ioSurfacePlaneHeight(')
    s = once(s, "// A cursor surface's glyph rectangle", '#include "Image.inc"\n' + "// A cursor surface's glyph rectangle")
    s = once(s, 'Mapped *mapped, bool base)\n{', '''Mapped *mapped, bool base)
{
    if (y700Image(surface).layout != y700frame::Layout::linear) return false;''')
    # Keep object layout for the I timing callbacks. Drop old global-fence RPCs.
    s = span(s, "    // The GPU's fence rule", "    bool fGpuFences;")
    s = once(s, 'const OSSymbol *fGpuFenceSymbol;', 'const OSSymbol *fGpuFrameSymbol;')
    s = span(s, '    bool gpuFence(', '    const OSSymbol *fDpuVsyncSymbol', '''
    bool waitFrame(const Job &, uint32_t &);
    const OSSymbol *reservedFenceSlots[3]{};
''')
    s = span(s, '    unsigned gpuFence = 1;', '    fDpuVsyncSymbol =', '''
    fGpuFrameSymbol = OSSymbol::withCStringNoCopy(kGpuFrameFunction);
    fGpuFences = fGpuFrameSymbol != nullptr;
''')
    s = span(s, '    OSSafeReleaseNULL(fGpuFenceSymbol);', '    OSSafeReleaseNULL(fGpuWaitSymbol);',
             '    OSSafeReleaseNULL(fGpuFrameSymbol);\n')
    s = once(s, '    OSSafeReleaseNULL(fGpuWaitSymbol);\n', '')
    s = span(s, '    uint64_t submitHoldWatermark =', '    if (waitLock) {')
    s = span(s, '    gopcompose::SwapSync sync{};', '    for (const void *taken : change.taken)', '''
    gopcompose::LayerChange change;
    Job job = fPipe.swapJob(layers, false, 0, fFlipMode, &change);
    erhaiTrace(fTrace, kErhaiTraceSwapProgram, swapID, 0, uint32_t(job.content));
''')
    s = re.sub(r'^ +fSwapSync\..*\n', '', s, flags=re.M)
    s = span(s, '// The newest fence the GPU handed out', 'void NativeGopDisplay::copyThreadMain',
             '#include "Wait.inc"\n\n')
    s = span(s, '        bool answered = false;', '        bool flipped = false;', '''
        uint32_t fence = 0;
        const bool retired = waitFrame(job, fence);
        const bool covered = retired && (job.base || job.overlay);
        erhaiTrace(fTrace, kErhaiTraceFenceDone, uint32_t(job.content), fence,
                   (retired ? 1u : 0u) | (covered ? 2u : 0u) | (fence ? 4u : 0u) | (job.refresh ? 8u : 0u));
''')
    # The old verdict treated an unfenced swap as drawable even after an error.
    s = once(s, 'const bool panelFinished = !fNeedFenced || (job.refresh ? gpuRetired(fNeedFence) : retired);',
             'const bool panelFinished = retired;')
    s = once(s, 'switch (gopcompose::verdict(job, retired,', 'switch (!retired ? gopcompose::Verdict::Unfinished : gopcompose::verdict(job, retired,')
    # A producer can reuse the previous surface. When returning to the boot
    # framebuffer probe that surface again, without waiting on a second frame.
    s = once(s, '''                if (fallback.preserve)
                    compose(fallback.plan, fallback.job, fFlippedSurface, nullptr, gopcompose::Overlay{}, Rect{}, &preserved);''',
             '''                if (fallback.preserve) {
                    auto previous = fallback.job;
                    previous.refresh = true;
                    uint32_t previousFence = 0;
                    if (y700Image(fFlippedSurface).layout == y700frame::Layout::linear &&
                        waitFrame(previous, previousFence))
                        compose(fallback.plan, fallback.job, fFlippedSurface, nullptr, gopcompose::Overlay{}, Rect{}, &preserved);
                }''')
    return s


def panel_rate(s):
    # The copy worker can read the nominal period outside the display work loop.
    s = once(s, '    uint32_t fRefreshHz;', """    uint32_t fRefreshHz;
    uint32_t panelHz() const { return __atomic_load_n(&fRefreshHz, __ATOMIC_ACQUIRE); }
    uint32_t nominalHz() const {
        const uint32_t hz = panelHz();
        return hz ? hz : 60u;
    }""")
    s = once(s, '    fRefreshHz = sm8750dpu::kModes[0].hz;',
             '    __atomic_store_n(&fRefreshHz, sm8750dpu::kModes[0].hz, __ATOMIC_RELEASE);')
    s = once(s, 'display->fRefreshHz ? display->fRefreshHz : 60u', 'display->nominalHz()')
    s = s.replace('(fRefreshHz ? fRefreshHz : 60u)', 'nominalHz()')
    s = once(s, '1000000000ULL / fRefreshHz, &period', '1000000000ULL / panelHz(), &period')
    s = once(s, 'fRefreshHz, fWidthMM, fHeightMM', 'panelHz(), fWidthMM, fHeightMM')
    return s.replace(', fRefreshHz);', ', panelHz());')


def band_pool(s, work_start, storage):
    # Append the only new data member after the private I timing fields.
    s = once(s, 'using gopcompose::Job;', 'using gopcompose::Job;\nvoid *operator new(size_t, void *) noexcept;')
    tail = '    unsigned fSwapInfoRead, fSwapInfoWrite;'
    s = once(s, tail, tail + """
    struct BandPool;
    BandPool *fBands = nullptr;
    BandPool *reserveBands(const gopcompose::Plan &, unsigned, uint32_t);
    void releaseBands();""")
    s = once(s, '    IOLockFree(fCopyLock);\n    fCopyLock = nullptr;\n}',
             '    releaseBands();\n    IOLockFree(fCopyLock);\n    fCopyLock = nullptr;\n}')
    s = once(s, '    uint32_t *pending;\n};', """    uint32_t *pending;
    uint8_t *scratch;
    uint32_t *line, *overlayScratch, *scaleRows;
    gopscale::Axis *xmap;
};

""" + (HERE/'BandPool.inc').read_text())
    s = once(s, 'BandResult *, IOLock *, uint32_t *);', 'BandResult *, const BandWork &);')
    s = once(s, 'BandResult *result, IOLock *, uint32_t *)', 'BandResult *result, const BandWork &work)')
    s = span(s, '    const uint64_t lineBytes =', '    const auto geometry =')
    s = span(s, '    const uint64_t scratchBytes = scaled ?', '    gopscale::Rows scaleCache;', """    auto *line = work.line;
    auto *scratch = work.scratch;
    auto *overlayScratch = work.overlayScratch;
    auto *scaleRows = work.scaleRows;
    auto *xmap = work.xmap;
""")
    # The external IOMFB has its VBL gate immediately after this error block.
    start = s.index('    uint32_t *line = static_cast<uint32_t *>(IOMalloc(lineBytes));')
    end = '        result->aborted = true;\n        return;\n    }\n'
    s = once(s, s[start:s.index(end, start) + len(end)], '')
    s = span(s, '    if (scaleRows) IOFree(scaleRows, scaleBytes);', '\n}\n\nvoid NativeGopDisplay::copyBandThreadMain')
    s = once(s, 'w->result, w->doneLock, w->pending);', 'w->result, *w);')
    for index in ('i', '0'):
        s = once(s, f'&results[{index}], bandLock, &pending);', f'&results[{index}], works[{index}]);')
    s = span(s, work_start, '    unsigned bandCount = 0;', storage)
    for cond in ('i < plan.count', 'j < count'):
        s = once(s, cond + ' && bandCount < 16;', cond + ';')
    # Drop borrowed row descriptors and stack pointers only after the join.
    return once(s, '        aborted |= result.aborted;', '        aborted |= result.aborted;\n        works[i] = {};')


def check_band_worker(obj):
    code = sp.check_output(['llvm-objdump', '-dr', obj], text=True)
    blocks = re.split(r'(?m)^[0-9a-fA-F]+ <', code)
    worker, = [b for b in blocks if b.startswith('__ZN') and '11composeBandE' in b.splitlines()[0]]
    if '_IOMalloc' in worker or '_IOFree' in worker or not re.search(r'\bdsb\s+sy\b', worker):
        raise ValueError(f'{obj}: expected allocation-free composeBand with a WC store barrier')


def retire_panel(s):
    s = once(s, '    void releaseBands();', '''    void releaseBands();
    bool fBootPending = false;
    void updatePanelRetry(const Job &job, bool pending) {
        // Without a base or an enabled refresh policy, only a pending
        // retirement can make progress on the next VBL.
        __atomic_store_n(&fUnfinished, pending || (job.base && fRefreshPolicy), __ATOMIC_RELEASE);
    }
    // A missing layer zero stops refresh jobs. Neither a failed copy nor
    // an unfinished cursor may leave the previous base on the boot frame.
    void clearDroppedBase(const Job &job) {
        if (job.refresh || job.kind != Job::kFull || job.base || !fScanout) return;
        for (uint64_t y = 0; y < fVideo.v_height; ++y) {
            auto *row = reinterpret_cast<volatile uint32_t *>(fScanout + y * fVideo.v_rowBytes);
            for (uint64_t x = 0; x < fVideo.v_width; ++x) row[x] = gopcompose::kBlack;
        }
        __asm__ volatile("dsb sy" ::: "memory");
    }
    static bool uncertainFlip(const Sm8750DpuFlipRequest &r) {
        return r.result == kSm8750DpuFlipLatch || r.result == kSm8750DpuFlipFault;
    }
    void preservePanel(const gopcompose::UnfinishedBootBack &fallback, bool &preserved) {
        if (!fallback.preserve || y700Image(fFlippedSurface).layout != y700frame::Layout::linear) return;
        auto previous = fallback.job;
        previous.refresh = true;
        uint32_t fence = 0;
        if (waitFrame(previous, fence))
            compose(fallback.plan, fallback.job, fFlippedSurface, nullptr, gopcompose::Overlay{}, Rect{}, &preserved);
    }
    bool retireToBoot(const Job &job, Sm8750DpuFlipRequest &request, bool copied) {
        // Even the first flip can time out with a producer window pending.
        const bool exposed = fPanel.flipped || __atomic_load_n(&fBootPending, __ATOMIC_ACQUIRE) || uncertainFlip(request);
        const bool boot = dpuFlip(nullptr, &request);
        const bool pending = !boot && (exposed || uncertainFlip(request));
        if (boot) {
            setFlippedSurface(nullptr, {});
            fPanel.flipped = false;
            fPanel.cursor = {};
        }
        if (!copied || !boot) {
            fPanel.current = false;
            updatePanelRetry(job, pending);
        }
        // A swap that removes layer zero can already have stopped software VBL.
        if (!__atomic_exchange_n(&fBootPending, pending, __ATOMIC_ACQ_REL) && pending && fJobDone)
            fJobDone->interruptOccurred(nullptr, nullptr, 0);
        return boot;
    }''')
    s = once(s, '        gopcompose::abortedJob(fPanel, plan, onPanel);', '''        gopcompose::abortedJob(fPanel, plan, onPanel);
        clearDroppedBase(job);
        if (!job.refresh && plan.bootBack && (fDpu || fPanel.flipped)) retireToBoot(job, request, false);
        else if (!job.refresh && !job.base) updatePanelRetry(job, false);''')
    s = once(s, '        if (compose(plan, job, base, cursor, o, onPanel, &copied)) return;', '''        if (compose(plan, job, base, cursor, o, onPanel, &copied)) {
            if (plan.bootBack) retireToBoot(job, request, false);
            return;
        }''')
    s = once(s, '            bootBack = fallback.bootBack;', '            bootBack = fallback.bootBack;\n            clearDroppedBase(job);')
    s = span(s, '                if (fallback.preserve) {', '                Sm8750DpuFlipRequest request;',
             '                if (job.base) preservePanel(fallback, preserved);\n')
    s = once(s, '        __atomic_store_n(&fUnfinished, true, __ATOMIC_RELEASE);',
             '        updatePanelRetry(job, __atomic_load_n(&fBootPending, __ATOMIC_ACQUIRE));')
    s = span(s, '                Sm8750DpuFlipRequest request;\n                dpuFlip(nullptr, &request);',
             '            static unsigned undrawn;', '''                Sm8750DpuFlipRequest request{};
                if (retireToBoot(job, request, false))
                    GOPLOG("flip mode: boot framebuffer restored (preserved %u)\\n", unsigned(preserved));
            }
''')
    s = once(s, '''            if (!dpuFlip(nullptr, &request)) return;
            setFlippedSurface(nullptr, {});''', '''            if (!retireToBoot(job, request, copied)) return;''')
    s = once(s, 'if (display->completeInFlight() || wake)',
             'if (display->completeInFlight() || wake || __atomic_load_n(&display->fBootPending, __ATOMIC_ACQUIRE))')
    s = once(s, '    // The refresh countdown of the frame on screen', '''    const bool retiring = __atomic_load_n(&fBootPending, __ATOMIC_ACQUIRE);
    if (retiring) {
        IOLockLock(fCopyLock);
        IOLockWakeup(fCopyLock, &fSlot, true);
        IOLockUnlock(fCopyLock);
    }
    // The refresh countdown of the frame on screen''')
    # The service may have disabled IRQs on a fault. Reuse the software VBL
    # until the DPU confirms boot, even with no layer from which to redraw.
    s = once(s, '        fHwVsyncLive && fVsyncEvent != nullptr,',
             '        !retiring && fHwVsyncLive && fVsyncEvent != nullptr,')
    s = once(s, '    while (!fCopyStop) {', '    Job job;\n    while (!fCopyStop) {')
    s = once(s, '''        Job job;
        if (!fPanelPower.canPresent() || !gopcompose::takeJob(fSlot, fBusy, &job)) {''',
             '''        const bool retiring = __atomic_load_n(&fBootPending, __ATOMIC_ACQUIRE);
        if (!fPanelPower.canPresent() || (!retiring && !gopcompose::takeJob(fSlot, fBusy, &job))) {''')
    s = once(s, 'const bool retired = waitFrame(job, fence);', 'const bool retired = !retiring && waitFrame(job, fence);')
    s = once(s, '        erhaiTrace(fTrace, kErhaiTraceFenceDone,', '        if (!retiring) erhaiTrace(fTrace, kErhaiTraceFenceDone,')
    s = once(s, '        runJob(job, retired, covered, &flipped);', '''        if (retiring) {
            Sm8750DpuFlipRequest request{};
            retireToBoot(job, request, false);
        } else runJob(job, retired, covered, &flipped);''')
    s = once(s, '        uint64_t done = 0;', '''        if (__atomic_load_n(&fBootPending, __ATOMIC_ACQUIRE)) {
            // Keep the busy job and its references. Power and stop requests
            // may have arrived while the DPU call ran outside the lock.
            if (!fCopyStop && !fPanelPower.pending)
                IOLockSleep(fCopyLock, &fSlot, THREAD_UNINT);
            continue;
        }
        uint64_t done = 0;''')
    return once(s, '''    IOLockUnlock(fCopyLock);
    if (fPanelNeedsWake || fPanelTouch)''', '''    const bool held = fBusy.serial != 0;
    fBusy = {};
    IOLockUnlock(fCopyLock);
    if (held) releaseJob(job);
    if (fPanelNeedsWake || fPanelTouch)''')


def panel(s):
    s = panel_rate(s)
    setter = '    IOReturn set_digital_out_mode(unsigned int, unsigned int) override;'
    s = once(s, setter, setter + '\n#include "ModeBlock.inc"')
    s = '#define Y700_TURNIP_PANEL 1\n' + s
    s = once(s, '        request->format = layout.format;', '''        request->format = layout.format;
        const auto image = y700Image(surface);
        if (image.layout == y700frame::Layout::invalid) return false;
        if (image.tiled()) {
            if (!normalized || !producerComplete) return false;
#ifdef Y700_TM03
            if (geometry && (!y700frame::panelUpscale(image.width, image.height, image.bytes) ||
                             geometry->source != gopcompose::panelRect(image.width, image.height) ||
                             geometry->destination != gopcompose::panelRect(1904, 3040))) return false;
#else
            if (geometry) return false;
#endif
            request->format = y700frame::kUbwc;
            request->offset = image.offset;
            request->rowBytes = image.pitch;
            normalized = false;
        }''')
    s = once(s, '    if (plan.tryFlip) {', '''    const bool tiled = y700Image(base).tiled();
    if (tiled && fFlipMode && !scaled && covered && !plan.cursorOnlyFlip)
        plan.tryFlip = true;
    if (plan.tryFlip) {''')
    s = once(s, 'nullptr : base, &request, frameCovered,', 'nullptr : base, &request, tiled ? covered : frameCovered,')
    if os.environ.get('Y700_TM03'):
        # A retry of a timed-out frame completed its own GPU wait. The
        # previous swap's fFrameCovered remains false until another swap.
        s = once(s, 'tiled ? covered : frameCovered,', '(tiled || scaled) ? covered : frameCovered,')
    s = once(s, '    if (fDamageMode && !*flipped', '''    // Even an empty damage plan can have attempted a direct flip.
#ifdef Y700_TM03
    // A successful VBL retry can leave refresh ticks queued. A scaled
    // surface already being scanned needs no work on those ticks.
    if (tiled && scaled && fPanel.flipped && !plan.tryFlip && !plan.count) return;
#endif
    if (!*flipped && uncertainFlip(request)) plan.bootBack = true;
    if (!*flipped && (tiled || (plan.bootBack && !plan.count))) {
#ifdef Y700_TM03
        // Never blend tiled bytes. On a definite refusal, keep a readable
        // previous frame on the boot buffer before retiring its surface.
        if (tiled && scaled && !job.refresh && !uncertainFlip(request) && fPanel.flipped) {
            bool preserved = false;
            preservePanel(gopcompose::unfinishedBootBack(fPanel, false, fFlippedSurface, fFlippedGeometry, whole), preserved);
        }
#endif
        retireToBoot(job, request, false);
        return;
    }
    if (fDamageMode && !*flipped''')
    s = band_pool(s, '    BandWork works[16] = {};', """    auto *bands = reserveBands(plan, workerCount, scaled ? baseRows.width : 0);
    if (!bands) {
        // A dropped swap cannot be the base of the next damage-only job.
        if (!job.refresh && job.kind == Job::kFull) fPanel.current = false;
        return true;
    }
    auto *works = bands->works;
    auto *results = bands->results;
""")
    s = retire_panel(s)
    for arg, short in [('native-gop-display-builtin', 'yg'), ('native-gop-display-flip-lossless', 'yl'),
                       ('sm8750-dpu-flip', 'yf'), ('erhai-backlight', 'y7bl')]:
        s = once(s, f'"{arg}"', f'"{short}"')
    s = once(s, 'using gopcompose::Rect;', '''using gopcompose::Rect;
extern "C" uint32_t y700_setup_timings(void *, void *, const void *);
extern "C" uint32_t y700_active_timing(const void *);
extern "C" IOReturn y700_get_timing_attributes_gated(const void *, uint64_t *, bool);
extern "C" IOReturn y700_set_digital_out_mode(void *, uint32_t, uint32_t);
extern "C" void y700_cursor_register(struct sysctl_oid *);
extern "C" void y700_cursor_layers(void *, const gopcompose::SwapLayers &, uint32_t);
extern "C" bool y700_cursor_flip(void *, void *, Sm8750DpuFlipRequest *, bool,
        const gopcompose::BaseGeometry *, bool, void *, const gopcompose::Overlay *, const Rect *);''')
    s = once(s, 'sysctl_register_oid(&gCopyThreadsOid);', 'y700_cursor_register(&gCopyThreadsOid);')
    s = once(s, '    noteLayers(layers, swapID);', '    y700_cursor_layers(this, layers, swapID);')
    s = once(s, 'const bool flipOk = dpuFlip(', 'const bool flipOk = y700_cursor_flip(this, ')
    s = s.replace('dpuFlip(nullptr, &request)', 'y700_cursor_flip(this, nullptr, &request, false, nullptr, false, nullptr, nullptr, nullptr)')
    s = span(s, 'static bool appendTiming(OSArray *timings', '// IOAV Default RGB')
    s = once(s, 'bool NativeGopDisplay::createDisplayAttributes()\n{',
             'bool NativeGopDisplay::createDisplayAttributes()\n{\n    uint32_t activeTiming = 0;')
    s = span(s, '        const sm8750dpu::Mode *mode = &sm8750dpu::kModes[0];',
             '        // The serial number is the size:', '''        activeTiming = y700_setup_timings(timings, timingColors, this);
        if (!activeTiming) break;
''')
    s = once(s, 'set_digital_out_mode(kColorID, kTimingID)', 'set_digital_out_mode(kColorID, activeTiming)')
    # Verify each private layout assumption of the already staged I timing object.
    offsets = (ROOT/'y700_refresh/gop_refresh.cpp').read_text()
    checks = []
    for name, value, member in re.findall(r'constexpr uintptr_t kOff(\w+) = (0x[\da-f]+)u;.*?// \w+ ([\w.]+)', offsets):
        checks.append(f'    static_assert(__builtin_offsetof(NativeGopDisplay, {member}) == {value});')
    if len(checks) != 12:
        raise ValueError('unrecognized I timing object')
    checks.append('    static_assert(kDisplayWidth == 0x21b0 && kDisplayHeight == 0x21b4);')
    s = span(s, '    uint64_t *words = reinterpret_cast<uint64_t *>(attributes);',
             '// The mode of a color and a timing element', '\n'.join(checks) + '''
    return y700_get_timing_attributes_gated(this, reinterpret_cast<uint64_t *>(attributes), fixed);
}

''')
    start = s.index('IOReturn NativeGopDisplay::set_digital_out_mode(')
    return s[:start] + span(s[start:], '    if (colorID != kColorID)', '// AppleParavirtDisplay: dots per inch',
                           '    return y700_set_digital_out_mode(this, colorID, timingID);\n}\n\n')


if __name__ == '__main__':
    work, upstream = map(Path, sys.argv[1:])
    board_header(work)
    src = (upstream/GOP).read_text().splitlines(keepends=True)
    decl = ''.join(line for line in src if re.match(r'uint(32|64)_t ioSurface(PlaneElementWidth|PlaneElementHeight|CompressionTypeOfPlane|AllocSize)\(', line))
    if decl.count('__asm(') != 4:
        raise ValueError('unexpected IOSurface ABI')
    internal = (ROOT/'y700-macos'/GOP).read_text()
    (work/GOP).write_text(adapt((work/GOP).read_text(), decl))
    body = panel(adapt(internal, decl))
    if os.environ.get('Y700_TM03'):
        import shot
        body = shot.gop(body, work, upstream)
    (work/'Internal.cpp').write_text(body)
