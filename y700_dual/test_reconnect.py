# SPDX-License-Identifier: LicenseRef-MITNC-1.0
"""Exercise the generated GLINK inbox and UCSI/port callbacks without a device."""
from pathlib import Path
import subprocess as sp
import sys
import tempfile
from unittest.mock import patch

HERE = Path(__file__).resolve().parent
ROOT = HERE.parent
sys.path[:0] = [str(ROOT/'y700_peripherals'), str(ROOT/'y700_turnipmetal')]
import additions
import board
import dock_sleep
import overlay


def run(w):
    # Capture the actual I owner just before compilation.
    with patch.object(board, 'kernel', side_effect=StopIteration):
        try:
            board.supply(w, w, None, [])
        except StopIteration:
            pass
    overlay.POWER = overlay.WORK = w
    overlay.prepare()
    source = (w/'ErhaiPower.cpp').read_text()
    dual = additions.dual_source(w/'Dual.c')
    source = dock_sleep.power_source(source)
    dual.write_text(dock_sleep.dual_source(dual.read_text()))

    def section(start, end):
        i = source.index(start)
        return source[i:source.index(end, i+len(start))]

    (w/'inbox.inc').write_text(section('constexpr unsigned slots', '// Low 32 bits') +
                               section('static void link(', 'struct Session {'))
    (w/'dequeue.inc').write_text(section('            packet = runtime.inbox', '            IOLockUnlock(runtime.lock);'))
    (w/'dispatch.inc').write_text(section('static void dispatch(const Frame &f, uint64_t now) {',
                                          '    if (pbat_le32(f.bytes) == SM8750_CONTRACT_OWNER)') + '}\n')
    (w/'route.inc').write_text(section('        const bool checkingStatus = session.wire.checking(c, now);',
                                       '        if (change == 2 && c.valid'))
    (w/'pump.inc').write_text(section('    if (portEvents) {\n        uint32_t generation;',
                                      '    if (s.subscribe) {'))
    (w/'relink.inc').write_text(section('        if (ready && session.contract.quarantined && relinkAt',
                                        '        // Drain every queued reply'))
    (w/'wake.inc').write_text(section('                session.wire.invalidate(wokeAt);',
                                      '                session.refresh = 0;'))
    flags = ['-O1', '-Wall', '-Wextra', '-Werror', '-fsanitize=address,undefined',
             '-fno-sanitize-recover=all', '-I', w, '-I', HERE, '-I', board.drivers/'common/include',
             '-I', board.power/'Sm8750Power', '-I', board.power.parent/'dp']
    for name, src in [('dual', dual), ('events', HERE/'Y700Events.c')]:
        sp.run(['/usr/bin/clang', '-std=gnu11', '-DMODEL', *flags, '-c', src, '-o', w/(name+'.o')], check=True)
    sp.run(['/usr/bin/clang++', '-std=c++17', '-DPORT_MODEL', '-DY700_DOCK_SLEEP', *flags,
            HERE/'test_reconnect.cpp', ROOT/'y700_peripherals/ports.cpp', w/'events.o', w/'dual.o',
            '-o', w/'reconnect'], check=True)
    sp.run([w/'reconnect'], check=True)


if __name__ == '__main__':
    with tempfile.TemporaryDirectory() as tmp:
        run(Path(tmp).resolve())
