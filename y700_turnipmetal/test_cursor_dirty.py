# SPDX-License-Identifier: LicenseRef-MITNC-1.0
"""Pair the generated panel caller with the I probe and actual flip service."""
from pathlib import Path
import os
import subprocess as sp
import tempfile

import display
from display import HERE, ROOT, GOP
import panel


def build(out, source):
    def part(start, end):
        i = source.index(start)
        return source[i:source.index(end, i)]

    refresh = ROOT/'y700_refresh'
    # Keep the existing read-only sysctl model and the real forwarding symbols.
    probe = (refresh/'test_cursor_probe.cpp').read_text().split('static SwapLayers layers')[0]
    (out/'Probe.inc').write_text(probe)
    endpoint = (HERE/'test_boot_reply.cpp').read_text()
    end = endpoint.index('\n};', endpoint.index('struct Endpoint : Rig'))
    (out/'Endpoint.inc').write_text(endpoint[:end+3]+'\n')
    receiver = source[source.index('bool NativeGopDisplay::dpuFlip('):]
    (out/'SendCursor.inc').write_text(receiver[receiver.index('\n{'):receiver.index('\n}')+2])
    # Take exactly the cursor and boot-retirement methods. The copy-thread
    # power state following these methods has its own staged queue fixture.
    boot = part('    static bool uncertainFlip(', '\n};')
    (out/'CursorBoot.inc').write_text(boot[:boot.index('        return boot;\n    }')+len('        return boot;\n    }')])
    run = part('    const bool frameCovered = job.refresh', '        if (flipOk) {')
    # runJob returns void. This slice reports whether the call was accepted.
    idle = 'if (fPanel.flipped && !plan.tryFlip && !plan.count) return;'
    run = display.once(run, idle, idle.replace('return;', 'return false;'))
    (out/'FrameCursor.inc').write_text(run+'''
        response = request;
        if (flipOk) {
            if (!plan.cursorOnlyFlip) setFlippedSurface(base, geometry);
            gopcompose::commitJob(fPanel, plan, true, onPanel);
        }
        return flipOk;
    }
    (void)tiled;
    (void)copied;
    (void)latched;
    return false;
''')
    exe = out/'cursor-dirty'
    sp.run([os.environ.get('Y700_HOST_CXX','/usr/bin/clang++'), '-std=c++20', '-Wall', '-Wextra', '-Werror', '-O1',
            '-fsanitize=address,undefined', '-fno-sanitize-recover=all',
            '-I', out, '-I', HERE, '-I', panel.I, '-I', panel.I/'tests',
            '-I', ROOT/'y700-macos'/GOP.parent, '-I', refresh,
            HERE/'test_cursor_dirty.cpp', '-o', exe], check=True)
    return exe


def test(out, source):
    exe = build(out, source)
    for case in ('consumer', 'linear', 'ubwc'):
        sp.run([exe, case], check=True, timeout=45)


if __name__ == '__main__':
    import tm03
    os.environ['Y700_TM03'] = '1'
    with tempfile.TemporaryDirectory() as tmp:
        out = Path(tmp)/'panel'
        panel.prepare(out, tm03.UP)
        panel.test(out)
        test(out, display.panel(display.adapt((ROOT/'y700-macos'/GOP).read_text(), '')))
