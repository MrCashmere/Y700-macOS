# SPDX-License-Identifier: BSD-2-Clause-Patent
"""Exercise the deployed worker's DP route without IOKit or vendor audio files."""
from pathlib import Path
import subprocess
import sys
import tempfile

import overlay


def stage(out):
    overlay.worker(out)
    overlay.frontend(out)
    worker = (out / 'ErhaiAudio.cpp').read_text()
    hal = (out / 'Sm8750AudioDevice.cpp').read_text()
    graph = (overlay.here.parent / 'y700_usb3/dp_audio/Graph.cpp').read_text()
    # Test only the public stream, MAP, PREPARE, START and their reversals.
    # No device graph or stand-in ACDB. Keep Graph::init and the buffer checks.
    (out / 'Stream.inc').write_text(
        graph[:graph.index('constexpr uint8_t device[]')] +
        graph[graph.index('uint32_t openStream('):graph.index('    step("DP Rx"')] +
        graph[graph.index('    step("PCM playback"'):])
    # Step the actual worker from its request snapshot to its sleep decision.
    (out / 'Playback.inc').write_text(
        worker[worker.index('namespace {'):worker.index('void worker(')] +
        'constexpr bool captureResources=true;\n' +
        worker[worker.index('    bool spfAnnounced='):worker.index('    for(;;) {')] +
        'bool turn() {\n' +
        worker[worker.index('        Message m;'):worker.index('        if(!wakeup &&')] +
        '    wakeup=false; IOLockUnlock(lock); return needStart;\n}\n}\n' +
        worker[worker.index('extern "C" bool y700_dp_sound('):worker.index('class ErhaiAudio :')] +
        hal[hal.index('static bool plugged('):hal.index('#include "AudioDataSource.h"')])


def run(out):
    stage(out)
    subprocess.run([sys.executable, '-B', overlay.audio / 'board-header.py',
                    overlay.repo / 'boards/erhai/board.toml', out / 'ErhaiAudioBoard.h'], check=True)
    flags = ['-Wall', '-Wextra', '-Werror', '-O1', '-fsanitize=address,undefined',
             '-fno-sanitize-recover=all', '-I', out, '-I', overlay.here, '-I', overlay.audio,
             '-I', overlay.src, '-I', overlay.here.parent / 'y700_usb3/dp_audio']
    objects = []
    for name in ('Sm8750Gpr', 'AudioSequence', 'Sm8750AudioReach'):
        objects.append(out / (name + '.o'))
        subprocess.run(['cc', '-std=c11', *flags, '-c', overlay.src / (name + '.c'),
                        '-o', objects[-1]], check=True)
    binary = out / 'playback'
    subprocess.run(['c++', '-std=c++20', *flags, overlay.here / 'test_playback.cpp',
                    *objects, '-o', binary], check=True)
    for case in ('route', 'lost', 'period', 'retime', 'replug', 'refused', 'map', 'undo', 'timeout'):
        subprocess.run([binary, case], check=True)


if __name__ == '__main__':
    with tempfile.TemporaryDirectory() as tmp:
        run(Path(tmp))
