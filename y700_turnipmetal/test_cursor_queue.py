# SPDX-License-Identifier: BSD-2-Clause-Patent
"""Run the staged internal admission and completion rules on synthetic swaps."""
import os
from pathlib import Path
import subprocess as sp
import tempfile

import display
from display import ROOT, HERE, GOP


def build(work, source, sanitizer='address,undefined'):
    def part(start, end):
        i = source.index(start)
        return source[i:source.index(end, i)]

    def function(start):
        return (part(start, '\n}')+'\n}\n').replace('NativeGopDisplay::', '')

    # Take the exact ABI 2 request layout used by the build.
    offsets = part('static constexpr size_t kCurrentSwap = 8192;', 'static constexpr size_t kSwapLayer1X')
    offsets += part('template <typename T> static T &at(', '\n')
    cursor = ''
    if 'namespace y700cursor {' in source:
        cursor = part('namespace y700cursor {', '} // namespace y700cursor')+'}\n'
    (work/'Types.inc').write_text(offsets+'\n'+cursor)
    member, = (line for line in source.splitlines() if '> fInFlight;' in line)
    # Only omit trace, geometry and first-frame statistics.
    submit = part('    gopcompose::SwapLayers layers;', '    if (layers.mask & 2) {')
    submit += part('    if (!fCursorMode) {', '    if (change.base) {')
    submit += part('    // The job and the completion rule in one step', '\n}')
    (work/'Admission.inc').write_text(submit)
    done = function('bool NativeGopDisplay::completeInFlight()')
    for name in ('retainJob', 'releaseJob'):
        done += function('void NativeGopDisplay::'+name+'(')
    done += function('void NativeGopDisplay::publishDisplayPower(')
    done += 'void powerChange() {\n' + part('    bool on = at<uint32_t>(this, kSystemPowerState)',
                                           '    if (on == fDisplayOn)') + '}\n'
    held = part('    bool panelHeld() const {', '    void updatePanelRetry(')
    if 'void blankTransition(bool on)' in source:
        held += '    bool fUnfinished = false;\n' + part('    uint64_t fBlankEpoch', '    // FC blank worker.')
    (work/'Methods.inc').write_text(member+'\n'+held+done)
    notify = source[source.index('IOReturn NativeGopDisplay::notify_swap_done_gated('):]
    (work/'Notify.inc').write_text(notify[notify.index('    finishSwap(swapID);'):notify.index('#if NATIVE_GOP_IOMFB_ABI')])
    inc = ROOT/'y700-macos'/GOP.parent
    exe = work/'cursor-model'
    sp.run([os.environ.get('Y700_HOST_CXX','/usr/bin/clang++'), '-std=c++20', '-O1', '-Wall', '-Wextra', '-Werror',
            '-fno-sanitize-recover=all', '-fsanitize='+sanitizer, '-DNATIVE_GOP_IOMFB_ABI=2', '-DY700_TM03=1',
            '-I', work, '-I', inc, '-I', inc.parent, HERE/'test_cursor_queue.cpp', '-o', exe], check=True)
    return exe


def test(work, source, sanitizer='address,undefined'):
    control = display.panel(display.adapt((ROOT/'y700-macos'/GOP).read_text(), ''))
    for label, body in (('control', control), ('candidate', source)):
        with tempfile.TemporaryDirectory(dir=work) as folder:
            exe = build(Path(folder), body, sanitizer)
            sp.run([exe, label], check=True, timeout=45)


if __name__ == '__main__':
    import cursor_queue
    os.environ['Y700_TM03'] = '1'
    with tempfile.TemporaryDirectory() as temp:
        w = Path(temp).resolve()
        # The same post-I stage used by the actual display build.
        src = display.panel(display.adapt((ROOT/'y700-macos'/GOP).read_text(), ''))
        test(w, cursor_queue.stage(src))
