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
#ifdef Y700_TM03
    bool fBootScaled = false, fPanelRejected = false, fRepeatJob = false;
    unsigned fPanelPolls = 0;
    // Keep the busy swap (and the old scanout) across a transient refusal.
    // A retry polls both producers; it never starts another two-second wait.
    bool deferPanel(const Job &job) {
        if (job.refresh || !job.base || !fRefreshPolicy || fPanelRejected ||
            __atomic_load_n(&fPanelPolls, __ATOMIC_ACQUIRE) >= gopcompose::kRefreshTicks) return false;
        fRepeatJob = true;
        return true;
    }
#endif
    bool panelHeld() const {
#ifdef Y700_TM03
        if (__atomic_load_n(&fPanelPolls, __ATOMIC_ACQUIRE)) return true;
#endif
        return __atomic_load_n(&fBootPending, __ATOMIC_ACQUIRE);
    }
    void updatePanelRetry(const Job &job, bool pending) {
        bool retry = job.base && fRefreshPolicy;
#ifdef Y700_TM03
        // A wake replays the last scanout even with periodic copies off.
        if (job.refresh && job.base && fPanel.flipped &&
            __atomic_load_n(&fUnfinished, __ATOMIC_ACQUIRE)) retry = true;
        // Recheck the latest snapshot once. VBL cannot repair a rejected ROI.
        if (job.refresh && fPanelRejected) retry = false;
#endif
        __atomic_store_n(&fUnfinished, pending || retry, __ATOMIC_RELEASE);
    }
    // A missing layer zero stops refresh jobs. Neither a failed copy nor
    // an unfinished cursor may leave the previous base on the boot frame.
    void clearDroppedBase(const Job &job) {
        if (job.refresh || job.base || !fScanout) return;
#ifdef Y700_TM03
        if (job.kind != Job::kFull && fPanel.cursor.empty()) return;
        if (!fPanel.flipped) fPanel.cursor = {};
#else
        if (job.kind != Job::kFull) return;
#endif
        for (uint64_t y = 0; y < fVideo.v_height; ++y) {
            auto *row = reinterpret_cast<volatile uint32_t *>(fScanout + y * fVideo.v_rowBytes);
            for (uint64_t x = 0; x < fVideo.v_width; ++x) row[x] = gopcompose::kBlack;
        }
        __asm__ volatile("dsb sy" ::: "memory");
    }
    static bool uncertainFlip(const Sm8750DpuFlipRequest &r) {
        return r.result == kSm8750DpuFlipLatch || r.result == kSm8750DpuFlipFault;
    }
#ifdef Y700_TM03
    bool keepCursorBase(const Job &job, Sm8750DpuFlipRequest &request) {
        // A cursor swap cannot release layer zero. Retire the old glyph
        // before releasing layer one, without touching the busy producer.
        if (!fHwCursor || !fPanel.flipped || fFlippedSurface != job.base ||
            (job.kind != Job::kCursor && !(job.refresh && job.overlay)) || uncertainFlip(request)) return false;
        if (!y700_cursor_flip(this, nullptr, &request, false, nullptr, true, nullptr, nullptr, nullptr))
            return false;
        fPanel.cursor = {};
        updatePanelRetry(job, false);
        return true;
    }
#endif
    void preservePanel(const gopcompose::UnfinishedBootBack &fallback, bool &preserved) {
        if (!fallback.preserve || y700Image(fFlippedSurface).layout != y700frame::Layout::linear) return;
        auto previous = fallback.job;
        previous.refresh = true;
        uint32_t fence = 0;
        if (waitFrame(previous, fence))
            compose(fallback.plan, fallback.job, fFlippedSurface, nullptr, gopcompose::Overlay{}, Rect{}, &preserved);
    }
    bool retireToBoot(const Job &job, Sm8750DpuFlipRequest &request, bool copied, bool *saved = nullptr) {
        // Even the first flip can time out with a producer window pending.
        const bool pendingBoot = __atomic_load_n(&fBootPending, __ATOMIC_ACQUIRE);
        const bool exposed = fPanel.flipped || pendingBoot || uncertainFlip(request);
#ifdef Y700_TM03
        const bool rejected = fPanelRejected;
        bool local = false;
        if (!saved) saved = &local;
#endif
        if (saved && !copied && !pendingBoot && job.base && fPanel.flipped) {
            const Rect whole = gopcompose::panelRect(uint32_t(fVideo.v_width), uint32_t(fVideo.v_height));
            preservePanel(gopcompose::unfinishedBootBack(fPanel, false, fFlippedSurface, fFlippedGeometry, whole), *saved);
        }
#ifdef Y700_TM03
        fPanelRejected = rejected;
#endif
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
#ifdef Y700_TM03
        // A refresh can now issue a real flip. A late latch still owns its
        // window even if a queued swap interrupted the fallback row copy.
        if (plan.bootBack && (fDpu || fPanel.flipped)) retireToBoot(job, request, false);
        else if (!job.refresh) {
            fPanel.current = false;
            updatePanelRetry(job, false);
        }
#else
        if (!job.refresh && plan.bootBack && (fDpu || fPanel.flipped)) retireToBoot(job, request, false);
        else if (!job.refresh && !job.base) updatePanelRetry(job, false);
#endif''')
    s = once(s, '        if (compose(plan, job, base, cursor, o, onPanel, &copied)) return;', '''        if (compose(plan, job, base, cursor, o, onPanel, &copied)) {
            if (plan.bootBack) retireToBoot(job, request, false);
            return;
        }''')
    s = once(s, '            bootBack = fallback.bootBack;', '            bootBack = fallback.bootBack;\n            clearDroppedBase(job);')
    s = span(s, '                if (fallback.preserve) {', '                Sm8750DpuFlipRequest request;')
    s = once(s, '        __atomic_store_n(&fUnfinished, true, __ATOMIC_RELEASE);',
             '        updatePanelRetry(job, __atomic_load_n(&fBootPending, __ATOMIC_ACQUIRE));')
    s = span(s, '                Sm8750DpuFlipRequest request;\n                dpuFlip(nullptr, &request);',
             '            static unsigned undrawn;', '''                Sm8750DpuFlipRequest request{};
#ifdef Y700_TM03
                if (keepCursorBase(job, request)) return;
                if (job.base && job.base != fFlippedSurface && y700Image(fFlippedSurface).tiled() &&
                    deferPanel(job)) return;
#endif
                if (retireToBoot(job, request, false, &preserved))
                    GOPLOG("flip mode: boot framebuffer restored (preserved %u)\\n", unsigned(preserved));
            }
''')
    s = once(s, '''            if (!dpuFlip(nullptr, &request)) return;
            setFlippedSurface(nullptr, {});''', '''            if (!retireToBoot(job, request, copied)) return;''')
    if os.environ.get('Y700_TM03'):
        # finishSwap may wake an all-completed waiter before the last
        # in-flight count is published. Recheck when all family queues
        # are empty, under the same lock used to arm the wait.
        s = once(s, """    if (fSubmittingSwaps == 0 && fSwapTimeline.outstandingCount) {
        fSwapTimeline.reconcileIdleQueue();
        thread_wakeup(reinterpret_cast<event_t>(&fSwapTimeline));
    }""", """    if (fSubmittingSwaps == 0) {
        if (fSwapTimeline.outstandingCount) fSwapTimeline.reconcileIdleQueue();
        if (fSwapWaitActive) thread_wakeup(reinterpret_cast<event_t>(&fSwapTimeline));
    }""")
    s = once(s, 'if (display->completeInFlight() || wake)',
             'if (display->completeInFlight() || wake || display->panelHeld())')
    s = once(s, '    // The refresh countdown of the frame on screen', '''    const bool retiring = panelHeld();
#ifdef Y700_TM03
    // refreshJob never decrements this countdown with the policy off.
    if (!fRefreshPolicy) fPipe.refreshLeft = 0;
#endif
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
    s = once(s, '            if (fPanelPower.wakeComplete) {', '''            if (fPanelPower.wakeComplete) {
#ifdef Y700_TM03
                // flipPanelEnd invalidated both the base and the cursor.
                // The last successful swap may have cancelled all ticks.
                if (fPanel.flipped && !panelHeld())
                    __atomic_store_n(&fUnfinished, true, __ATOMIC_RELEASE);
#endif''')
    s = once(s, '''        Job job;
        if (!fPanelPower.canPresent() || !gopcompose::takeJob(fSlot, fBusy, &job)) {''',
             '''        const bool retiring = __atomic_load_n(&fBootPending, __ATOMIC_ACQUIRE);
#ifdef Y700_TM03
        const bool polling = __atomic_load_n(&fPanelPolls, __ATOMIC_ACQUIRE) != 0;
        if (polling && fSlot.busy && !fSlot.job.refresh) {
            // No flip was armed. Transfer the slot's retained snapshot to the
            // busy job under the lock. The oldest swap still waits, so keep
            // its remaining poll budget even when only the cursor moved.
            const Job displaced = job;
            fSlot.job = gopcompose::mergeJobs(displaced, fSlot.job);
            gopcompose::takeJob(fSlot, fBusy, &job);
            IOLockUnlock(fCopyLock);
            releaseJob(displaced);
            IOLockLock(fCopyLock);
            continue;
        }
#endif
        if (!fPanelPower.canPresent() || (!panelHeld() && !gopcompose::takeJob(fSlot, fBusy, &job))) {''')
    s = once(s, '        const bool retired = waitFrame(job, fence);', '''#ifdef Y700_TM03
        Job probe = job;
        if (polling) probe.refresh = true;
        const bool retired = !retiring && waitFrame(probe, fence);
        fRepeatJob = false;
#else
        const bool retired = !retiring && waitFrame(job, fence);
#endif''')
    s = once(s, '        erhaiTrace(fTrace, kErhaiTraceFenceDone,', '        if (!retiring) erhaiTrace(fTrace, kErhaiTraceFenceDone,')
    s = once(s, '        runJob(job, retired, covered, &flipped);', '''        if (retiring) {
            Sm8750DpuFlipRequest request{};
            retireToBoot(job, request, false);
        } else runJob(job, retired, covered, &flipped);
#ifdef Y700_TM03
        if (fRepeatJob) {
            updatePanelRetry(job, true);
            if (__atomic_add_fetch(&fPanelPolls, 1u, __ATOMIC_ACQ_REL) == 1 && fJobDone)
                fJobDone->interruptOccurred(nullptr, nullptr, 0);
        } else if (polling) {
            __atomic_store_n(&fPanelPolls, 0u, __ATOMIC_RELEASE);
        }
#endif''')
    s = once(s, '        uint64_t done = 0;', '''        if (panelHeld()) {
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


def dirty_cursor(s):
    s = once(s, '#include "GopCompose.h"', '#include "CursorOp.h"\n#include "GopCompose.h"')
    # The request is local and zero-initialized. Pass the full-frame intent
    # through the unchanged I forwarding signature, including merged jobs.
    call = '        const bool flipOk = y700_cursor_flip('
    s = once(s, call, '''        if (!plan.cursorOnlyFlip && job.overlayChanged)
            request.cursor.op = kSm8750DpuCursorShowDirty;
''' + call)
    s = once(s, '    *request = {};', '''    const bool dirty = surface && !keepBase && request->cursor.op == kSm8750DpuCursorShowDirty;
    *request = {};''')
    service = 'fDpu->callPlatformFunction(fDpuFlipSymbol, false, request, handoff, nullptr, nullptr)'
    return once(s, '    if ('+service+' != kIOReturnSuccess)', '''    const bool redraw = dirty && request->cursor.op == kSm8750DpuCursorShow;
    if (redraw) request->cursor.op = kSm8750DpuCursorShowDirty;
    const auto status = ''' + service + ''';
    // The synchronous service has consumed the hint. The I probe and
    // status menu report only Keep/Hide/Show, and count latched separately.
    if (redraw) request->cursor.op = kSm8750DpuCursorShow;
    if (status != kIOReturnSuccess)''')


def panel_power(s):
    # The I timing object addresses later fields by offset. Keep the byte and pointer slots,
    # but never wait for ErhaiTouchPanel: Y700's Nt36536 answers only the rotation call.
    s = once(s, '#include "ErhaiTouchClient.h"\n', '')
    s = span(s, '    bool fPanelWantsTouch,', '    // The VBL tick while the display is off', '''    bool : 8;
    bool fPanelNeedsWake, fPanelBacklightOnly;
    alignas(void *) unsigned char fReservedPanelSlot[sizeof(void *)];
''')
    s = span(s, '    if (fDpuPanel) {\n        unsigned touch = 0;', '    if (fDpuPcc || fDpuPanel)')
    s = span(s, '        if (fPanelTouch)\n', '        return;\n    }\n\n    if (fPanelBacklightOnly)')
    s = span(s, '    if (fPanelWantsTouch) {', '    const IOReturn result = dpu->callPlatformFunction("Sm8750DpuPanel"')
    s = once(s, '    if (fPanelNeedsWake || fPanelTouch)', '    if (fPanelNeedsWake)')
    return once(s, '    OSSafeReleaseNULL(fPanelTouch);\n', '')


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
    if os.environ.get('Y700_TM03'):
        s = once(s, '            if (!normalized || !producerComplete) return false;',
                 '''            if (!normalized || !producerComplete) {
                request->result = kSm8750DpuFlipFormat;
                return false;
            }''')
        # Shown is zero. An RPC which does not fill the reply cannot
        # establish ownership of a producer window or confirm retirement.
        s = once(s, '    if (fDpu->callPlatformFunction(fDpuFlipSymbol,',
                 '''    request->result = kSm8750DpuFlipResults;
    if (fDpu->callPlatformFunction(fDpuFlipSymbol,''')
        s = once(s, '    static unsigned refusals;', '''    if (request->result == kSm8750DpuFlipResults)
        request->result = kSm8750DpuFlipLatch;
    static unsigned refusals;''')
        s = once(s, '    const bool panelFinished = retired;', '''    const bool panelFinished = retired;
    const bool retry = __atomic_load_n(&fUnfinished, __ATOMIC_ACQUIRE);
    // An old countdown tick may arrive after a successful GPU retry. A
    // busy poll for an already scanned frame is not a new failed swap.
    if (job.refresh && fPanel.flipped && !retry) return;''')
        s = once(s, 'switch (!retired ? gopcompose::Verdict::Unfinished : gopcompose::verdict(',
                 '''switch (!retired ? gopcompose::Verdict::Unfinished :
            job.refresh && retry ? gopcompose::Verdict::Draw : gopcompose::verdict(''')
        s = span(s, '    gopcompose::Plan plan = gopscale::plan(', '    Sm8750DpuFlipRequest request{};', '''    // A cursor can overtake a missed frame before its VBL retry. Plan
    // the complete snapshot, keeping the original refresh abort semantics.
    auto draw = job;
    if (base && (job.refresh || job.kind == Job::kCursor) &&
        (retry || (!fPanel.flipped && !fPanel.current))) {
        draw.kind = Job::kFull;
        draw.frameAll = true;
        draw.refresh = false;
        draw.flip = fFlipMode;
    }
    gopcompose::Plan plan = gopscale::plan(fPanel, draw, geometry, onPanel, whole, scaled, fFlipMode, false,
        gopcompose::damageAllowed(fDamageMode && !fDamageAuditOff && !fBootScaled, frameCovered, fullDue), fHwCursor);
''')
        s = once(s, '    if (plan.tryFlip) {', '''    const bool tiled = y700Image(base).tiled();
    if (fPanel.flipped && !plan.tryFlip && !plan.count) return;
    if (plan.tryFlip) {''')
        s = once(s, 'nullptr : base, &request, frameCovered,', 'nullptr : base, &request, covered,')
        s = once(s, '                if (scaled)\n                    setProperty("frames-dpu-scaled",',
                 '                if (scaled && latched && job.content && job.content != fPresentedContent)\n                    setProperty("frames-dpu-scaled",')
        s = once(s, '    gopcompose::commitJob(fPanel, plan, *flipped, onPanel);',
                 '''    if (*flipped || (plan.count && plan.full)) fBootScaled = !*flipped && scaled;
    gopcompose::commitJob(fPanel, plan, *flipped, onPanel);
    // A confirmed reshow is already visible. A subsequent wake latch
    // must not count that generation as a new presentation.
    if (*flipped && !latched) fPresentedContent = job.content;''')
    else:
        s = once(s, '    if (plan.tryFlip) {', '''    const bool tiled = y700Image(base).tiled();
    if (tiled && fFlipMode && !scaled && covered && !plan.cursorOnlyFlip)
        plan.tryFlip = true;
    if (plan.tryFlip) {''')
        s = once(s, 'nullptr : base, &request, frameCovered,', 'nullptr : base, &request, tiled ? covered : frameCovered,')
    s = once(s, '    if (fDamageMode && !*flipped', '''    // Even an empty damage plan can have attempted a direct flip.
#ifdef Y700_TM03
    if (!*flipped && request.result == kSm8750DpuFlipPaused) {
        if (deferPanel(job)) return;
        plan.bootBack = true;
    }
#endif
    if (!*flipped && uncertainFlip(request)) plan.bootBack = true;
    if (!*flipped && (tiled || (plan.bootBack && !plan.count))) {
#ifdef Y700_TM03
        if (tiled && (!plan.tryFlip || request.result == kSm8750DpuFlipFormat ||
                      request.result == kSm8750DpuFlipPlanes || request.result == kSm8750DpuFlipSize ||
                      request.result == kSm8750DpuFlipStride || request.result == kSm8750DpuFlipAlign))
            fPanelRejected = true;
        if (keepCursorBase(job, request)) return;
        // A rejected glyph need not blank a new compressed desktop. Ask
        // for its validated base with the old glyph explicitly hidden.
        // Only a later successful combined job counts as presented.
        if (tiled && covered && fFlipMode && !onPanel.empty() && !uncertainFlip(request) &&
            request.result != kSm8750DpuFlipPaused) {
            const bool cursorOff = request.result == kSm8750DpuFlipOff;
            if (y700_cursor_flip(this, base, &request, covered, scaled ? &geometry : nullptr,
                                false, nullptr, nullptr, nullptr)) {
                setFlippedSurface(base, geometry);
                plan.tryFlip = true;
                gopcompose::commitJob(fPanel, plan, true, {});
                fBootScaled = false;
                fPanelRejected |= cursorOff;
                updatePanelRetry(job, false);
                return;
            }
        }
        if (tiled && fPanel.flipped && base != fFlippedSurface && y700Image(fFlippedSurface).tiled() &&
            (request.result == kSm8750DpuFlipMemory || request.result == kSm8750DpuFlipSlots ||
             request.result == kSm8750DpuFlipClean) && deferPanel(job)) return;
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
    if os.environ.get('Y700_TM03'):
        s = dirty_cursor(panel_power(s))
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
        import cursor_queue
        import shot
        body = cursor_queue.stage(body)
        body = shot.gop(body, work, upstream)
    (work/'Internal.cpp').write_text(body)
