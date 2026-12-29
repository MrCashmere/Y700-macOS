# SPDX-License-Identifier: LicenseRef-MITNC-1.0
"""Compile the actual staged dispatch, worker body, join and copy-thread teardown."""
from pathlib import Path
import subprocess as sp
import tempfile
import os

import display
from display import GOP, HERE, ROOT
from panel import I


def test(work, source, sanitizer='address,undefined', *, external=False, blank_only=False):
    def part(start, end):
        i = source.index(start)
        return source[i:source.index(end, i)]

    def function(signature):
        return part(signature, '\n}') + '\n}\n'

    worker = part('struct NativeGopDisplay::BandWork {', "// A plan's rectangles into")
    copy = part('    bool aborted = false;\n    unsigned workerCount', '    if (sample && !aborted)')
    cls = part('    struct BandResult;', '    const uint8_t *surfaceBytes')
    cls += part('    struct FrameStats {', '    uint64_t fLastLitPerMille')
    cls += part('    unsigned fSwapInfoRead, fSwapInfoWrite;', '\n};')
    geometry = part('    const auto geometry = gopscale::resolve(job.geometry, baseRows.width', '    lap(prepareNs);')
    finish = part('    if (aborted)   // no statistics', '    uint64_t ns;')
    done = part('    IOLockLock(fCopyLock);\n    fCopyThreadDone = true;', '\n}')
    stop = function('void NativeGopDisplay::stopCopies()')
    # Same static_assert on Clang and GCC; only the host spelling differs.
    worker = display.once(worker, '__is_trivially_destructible(BandPool)',
                          'std::is_trivially_destructible_v<BandPool>')
    assert worker.count('__asm__ volatile("dsb sy" ::: "memory");') == 1
    worker = worker.replace('__asm__ volatile("dsb sy" ::: "memory");',
                            'std::atomic_thread_fence(std::memory_order_seq_cst);')
    assert cls.count('__asm__ volatile("dsb sy" ::: "memory");') == (0 if external else 1)
    cls = cls.replace('__asm__ volatile("dsb sy" ::: "memory");',
                      'std::atomic_thread_fence(std::memory_order_seq_cst);')
    flags = ['-I', ROOT/'y700-macos'/GOP.parent]
    if external:
        assert '#include "ExtPresent.inc"' in source and 'retireToBoot' not in source
        flags = ['-DY700_TURNIP_DP', '-I', (work/GOP).parent, '-I', HERE]
        layout = part('    bool externalDoubleActive() const', '    const char *logTag()')
        layout += function('bool NativeGopDisplay::ensureBuffers()')
        layout += 'void freeRows() {\n' + part('    if (fTables)\n', '    if (fThumbLuma)\n') + '}\n'
        layout += function('bool NativeGopDisplay::externalIdle()')
        layout += function('bool NativeGopDisplay::requestDpTiming(')
        layout += function('IOReturn NativeGopDisplay::set_digital_out_mode(')
        layout += function('void NativeGopDisplay::setExternalLayout(')
        layout += function('void NativeGopDisplay::externalPlugPoll()')
        cls += part('    bool extFrameActive(', '    uint32_t fExtDirect =')
        cls += part('    bool extFlipPresent(y700frame::Present,', '    bool extCompressed(')
        worker += (HERE/'ExtPresent.inc').read_text().split('bool NativeGopDisplay::extCompressed(')[0]
        run = part('void NativeGopDisplay::runJob(', '    // One count per content generation')
        methods = layout + run + '    (void)latched;\n}\n'
        (work/'External.inc').write_text(methods.replace('NativeGopDisplay::', ''))
        tick = part('    if (__atomic_load_n(&fExtOnline, __ATOMIC_ACQUIRE) &&', '    // A thumbnail that is due')
        (work/'Retry.inc').write_text(tick)
        gate = part('    *copied = false;\n    for (unsigned i = 0; i < plan.count;', '    uint64_t partialLaps')
        geometry = gate + '    (void)full; (void)refresh;\n' + geometry
    else:
        if '#define Y700_TM03 1' in source:
            flags.append('-DY700_TM03=1')  # The extracted methods omit the translation unit's defines.
        if blank_only:
            if 'void blankTransition(bool on)' not in source:
                raise ValueError('missing FC blank and wake integration')
            flags.append('-DY700_BLANK_WAKE=1')
        run = part('    const bool frameCovered = job.refresh', '    if (fDamageMode && !*flipped')
        run += part('    if (!*flipped && plan.count && compose(', '    if (!*flipped && plan.full && plan.count)')
        run += part('    if (!*flipped && plan.full && plan.count)', '    // One count per content')
        (work/'RunJob.inc').write_text(run)
        preserve = part('            bootBack = fallback.bootBack;', '            static unsigned undrawn;')
        unfinished = part('        erhaiTrace(fTrace, kErhaiTraceUnfinished,', '    case gopcompose::Verdict::Draw:')
        (work/'Preserve.inc').write_text(preserve + unfinished[:unfinished.index('        return;')])
        loop = function('void NativeGopDisplay::copyLoop()')
        loop += function('void NativeGopDisplay::jobDoneAction(')
        (work/'CopyLoop.inc').write_text(loop.replace('NativeGopDisplay::', ''))
        tick = function('IOReturn NativeGopDisplay::swap_begin_gated()')
        wake = tick[tick.index('    reconcileIdle_gated();\n    const bool retiring'):tick.index('    Job refresh;')]
        wake += tick[tick.index('    const goprefresh::VblDecision vbl ='):tick.index('    if (vbl.idleStopped')]
        (work/'Wake.inc').write_text(wake)
    (work/'Members.inc').write_text(cls + '\n    void done() {\n' + done + '\n    }\n')
    (work/'Worker.inc').write_text(worker + stop)
    (work/'Dispatch.inc').write_text(geometry + copy + finish)
    exe = work/'test_bands'
    sp.run([os.environ.get('Y700_HOST_CXX','clang++'), '-std=c++20', '-O1', '-Wall', '-Wextra', '-Werror', '-pthread',
            '-fsanitize='+sanitizer, '-fno-sanitize-recover=all',
            '-I', work, '-I', I, *flags, HERE/'test_bands.cpp', '-o', exe], check=True)
    sp.run([exe], check=True, timeout=45)
    body = part('void NativeGopDisplay::composeBand(', 'void NativeGopDisplay::copyBandThreadMain(')
    assert 'IOMalloc' not in body and 'IOFree' not in body


if __name__ == '__main__':
    with tempfile.TemporaryDirectory() as tmp:
        internal = (ROOT/'y700-macos'/GOP).read_text()
        test(Path(tmp), display.panel(display.adapt(internal, '')))
