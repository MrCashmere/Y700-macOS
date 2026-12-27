#!/usr/bin/env python3
# SPDX-License-Identifier: LicenseRef-MITNC-1.0
"""Link FC callers to each public vote model, including mismatched negative controls."""
import argparse
from pathlib import Path
import subprocess as sp
import tempfile

import lab
import tm03
from scheduler import sources


def build(out, trees):
    tm03.stage(out/'tm03')
    thermal = out/'tm03/thermal'
    body = (thermal/'SchedulerCallbacks.inc').read_text()
    (out/'caller.cpp').write_text("""// SPDX-License-Identifier: BSD-2-Clause-Patent
// Origin: yzddmr6/onepluspad-2pro-macos c5dee36, staged SchedulerCallbacks.inc
#include "Sm8750Bandwidth.h"
#include "Governor.h"
using namespace sm8750thermal;
struct IOSimpleLock;
""" + sources.part(body, 'struct SchedState {', '// Admission')
        + sources.part(body, 'void setFrequency(', 'governor::ThreadLoad *threadLoad(')
        + 'void reportCpu(unsigned d, uint32_t f) { setFrequency(d, f); }\n')
    (out/'host/IOKit').mkdir(parents=True)
    (out/'host/IOKit/IOTypes.h').write_text('#include "GpuHost.h"\n')
    san = ['-O1', '-Wall', '-Wextra', '-Werror', '-fsanitize=address,undefined', '-fno-sanitize-recover=all']
    cxx = ['clang++', '-std=c++23', '-pthread', *san]
    fixture = tm03.HERE/'test_vote_link.cpp'

    def run(*args):
        sp.run(args, cwd=out, check=True, timeout=60)

    for version, tree in trees.items():
        gpu, chip = tree/sources.G, tree/sources.A
        platform = chip/'platform/sm8750'
        flags = ['-I', tree/'drivers/common/include', '-I', tm03.HERE]
        run(*cxx, *flags, '-I', thermal, '-c', 'caller.cpp', '-o', f'cpu{version}.o')
        run(*cxx, *flags, '-DDISPLAY_CALLER', '-c', fixture, '-o', f'display{version}.o')
        flags += ['-DADRENO830_HOST_TEST', '-isystem', out/'host', '-I', tree/sources.T, '-I', gpu/'core',
                  '-I', chip, '-I', platform, '-I', tree/'drivers/common/rpmh']
        run('clang', '-std=c11', *san, *flags, '-c', platform/'Sm8750Rpmh.c', '-o', f'rpmh{version}.o')
        run(*cxx, *flags, '-c', platform/'Sm8750BandwidthVotes.cpp', '-o', f'votes{version}.o')
        run(*cxx, *flags, '-c', fixture, '-o', f'probe{version}.o')

    for caller in trees:
        for provider in trees:
            run(*cxx, f'cpu{caller}.o', f'display{caller}.o', f'rpmh{provider}.o', f'votes{provider}.o',
                f'probe{provider}.o', '-o', 'probe')
            result = sp.run([out/'probe'], cwd=out, capture_output=True, text=True, timeout=30)
            mismatch = (caller == 15) != (provider == 15)
            expected = 'CPU votes did not reach either cluster' if mismatch else 'dual scanout and both clusters reached their slots'
            if result.returncode != (42 if mismatch else 0) or result.stderr or result.stdout.strip() != expected:
                raise RuntimeError(f'v0.{caller} -> v0.{provider}: {result}')
            print(f'PASS v0.{caller} header -> v0.{provider} provider, {expected}')


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    trees = sources.inputs()
    for version in (16, 17):
        parser.add_argument(f'--v{version}', type=Path, default=trees[version])
    args = parser.parse_args()
    trees.update({16: args.v16.resolve(), 17: args.v17.resolve()})
    lab.require_upstream()
    for version, tree in trees.items():
        if (sources.git(tree, 'rev-parse', 'HEAD').strip() != sources.PINS[version]
                or sources.git(tree, 'status', '--porcelain')):
            parser.error(f'expected clean v0.{version} input')
    with tempfile.TemporaryDirectory() as tmp:
        build(Path(tmp).resolve(), trees)
