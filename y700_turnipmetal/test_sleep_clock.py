# SPDX-License-Identifier: BSD-2-Clause-Patent
"""Drive the generated PowerKit worker and its real charge write gate with two clocks."""
from pathlib import Path
import subprocess as sp
import tempfile
from test_dock_idle import HERE, build, dock_sleep, power_telemetry, supply


def section(text, begin, end):
    i = text.index(begin)
    return text[i:text.index(end, i+len(begin))]


def run(w, idle):
    source = w/'ErhaiPower.cpp'
    source.write_text(dock_sleep.power_source(supply(w), idle=idle))
    power_telemetry.direct(w)
    build.prepare(w)
    s = source.read_text()
    (w/'replay.inc').write_text((build.HERE/'test_board.cpp').read_text().split('static void restrictions()')[0])
    (w/'state.inc').write_text(section(s, 'constexpr uint32_t pdUp', '// Low 32 bits') +
                               section(s, 'static bool pdStop;', 'static IONotifier *chargeNotifier;') +
                               section(s, 'static bool refreshNow;', 'static IOLock *snapshotLock;') +
                               section(s, 'struct Session {', 'static Session session;') + 'static Session session;\n' +
                               section(s, 'static uint64_t uptimeMs()', 'static void signal()'))
    (w/'worker.inc').write_text(section((build.HERE/'Worker.inc').read_text(), 'static void chargeInputEvent()',
                                        '// Notify the worker') +
                                section(s, 'static void reset(uint32_t epoch', 'static void field(') +
                                section(s, 'static void dispatch(const Frame &', 'static void pump(uint64_t now)') +
                                section(s, 'static void worker(', 'static bool start(IOService'))
    flags = ['-Wall', '-Wextra', '-Werror', '-O1', '-fsanitize=address,undefined',
             '-fno-sanitize-recover=all', *build.flags(w), '-I', build.ROOT/'y700-macos/drivers/common/include']
    sp.run(['/usr/bin/clang', '-std=c11', *flags, '-c', w/'BatteryBattmgr.c', '-o', w/'codec.o'], check=True)
    sp.run(['/usr/bin/clang++', '-std=c++20', *flags, HERE/'test_sleep_clock.cpp',
            w/'codec.o', '-o', w/'clock'], check=True)
    sp.run([w/'clock'], check=True, timeout=15)


if __name__ == '__main__':
    for idle in (False, True):
        with tempfile.TemporaryDirectory() as d:
            run(Path(d).resolve(), idle)
