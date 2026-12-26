# SPDX-License-Identifier: LicenseRef-MITNC-1.0
"""Compile the actual staged dispatch, worker body, join and copy-thread teardown."""
from pathlib import Path
import subprocess as sp
import tempfile

import display
from display import GOP, HERE, ROOT
from panel import I


def test(work, source, sanitizer='address,undefined'):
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
    assert worker.count('__asm__ volatile("dsb sy" ::: "memory");') == 1
    worker = worker.replace('__asm__ volatile("dsb sy" ::: "memory");',
                            'std::atomic_thread_fence(std::memory_order_seq_cst);')
    assert cls.count('__asm__ volatile("dsb sy" ::: "memory");') == 1
    cls = cls.replace('__asm__ volatile("dsb sy" ::: "memory");',
                      'std::atomic_thread_fence(std::memory_order_seq_cst);')
    (work/'Members.inc').write_text(cls + '\n    void done() {\n' + done + '\n    }\n')
    (work/'Worker.inc').write_text(worker + stop)
    (work/'Dispatch.inc').write_text(geometry + copy + finish)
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
    wake = tick[tick.index('    reconcileIdle_gated();'):tick.index('    Job refresh;')]
    wake += tick[tick.index('    const goprefresh::VblDecision vbl ='):tick.index('    if (vbl.idleStopped')]
    (work/'Wake.inc').write_text(wake)
    exe = work/'test_bands'
    sp.run(['clang++', '-std=c++20', '-O1', '-Wall', '-Wextra', '-Werror', '-pthread',
            '-fsanitize='+sanitizer, '-fno-sanitize-recover=all',
            '-I', work, '-I', I, '-I', ROOT/'y700-macos'/GOP.parent, HERE/'test_bands.cpp', '-o', exe], check=True)
    sp.run([exe], check=True, timeout=45)
    body = part('void NativeGopDisplay::composeBand(', 'void NativeGopDisplay::copyBandThreadMain(')
    assert 'IOMalloc' not in body and 'IOFree' not in body


if __name__ == '__main__':
    with tempfile.TemporaryDirectory() as tmp:
        internal = (ROOT/'y700-macos'/GOP).read_text()
        test(Path(tmp), display.panel(display.adapt(internal, '')))
