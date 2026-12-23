#!/usr/bin/env python3
# SPDX-License-Identifier: LicenseRef-MITNC-1.0
"""Run Display I3 host regressions. For a staged arm64e build, use
../bin/python3 -B y700_refresh/test_f11.py --objects from the project root.
"""
from pathlib import Path
import os
import runpy
import shutil
import subprocess as sp
import sys
import tempfile

from f11 import HERE, ROOT, apply, derive

display = ROOT / 'y700-macos/drivers/soc/display'


def host(tmp):
    folder = derive(tmp).parent
    src = (display / 'Sm8750Dpu/DpuFlip.h').read_text()
    start = src.index('struct VblankGate {')
    (folder / 'gate.hpp').write_text(src[start:src.index('\n};', start) + 3] + '\n')
    switch = (HERE / 'test_switch.cpp').read_text()
    (folder / 'test_switch.cpp').write_text(switch)
    mocks = switch[:switch.index('int main()')]
    mocks = mocks.replace('bool osSymbolIsEqualTo(const void *, const char *) { return false; }',
                          'bool osSymbolIsEqualTo(const void *s, const char *c) { return !strcmp((const char *)s,c); }')
    mocks = mocks.replace('bool dpuVsyncFunction(const void *, void *, IOReturn *) { return false; }',
                          '#include "test_forward.inc"')
    (folder / 'mocks.inc').write_text(mocks)
    for source in (HERE / 'test_refresh.cpp', folder / 'test_switch.cpp', HERE / 'test_f11.cpp'):
        exe = tmp / source.stem
        sp.run(['xcrun', 'clang++', '-O2', '-std=c++17', '-fsanitize=address,undefined',
                '-fno-sanitize-recover=all', '-I', folder, '-I', HERE, '-I', display / 'NativeGopDisplay',
                source, '-o', exe], check=True)
        sp.run([exe], check=True)
    sp.run(['git', 'apply', '--reverse', HERE / 'i3-vsync.patch'], cwd=tmp, check=True)
    assert (folder / 'dpu_refresh.cpp').read_bytes() == (HERE / 'dpu_refresh.cpp').read_bytes()


def objects(tmp):
    os.environ['PATH'] = str(ROOT.parent / 'bin') + os.pathsep + os.environ['PATH']
    k = tmp / 'native-kexts'
    for name in ('Sm8750Dpu', 'NativeGopDisplay'):
        shutil.copytree(ROOT.parent / 'work/native-kexts' / name, k / name)
    refresh = runpy.run_path(str(HERE / 'build.py'))
    refresh['display'].k = k
    refresh['apply_refresh_overlay']()
    flip = k / 'Sm8750Dpu/DpuFlip.o'
    original = flip.read_bytes()
    flip.write_bytes(original + b'!')
    try:
        apply(tmp, k)
    except ValueError as exc:
        assert 'unexpected DpuFlip' in str(exc)
    else:
        raise AssertionError('unexpected baseline accepted')
    flip.write_bytes(original)
    apply(tmp, k)
    try:
        apply(tmp, k)
    except ValueError as exc:
        assert 'duplicate I3' in str(exc)
    else:
        raise AssertionError('duplicate overlay accepted')


if __name__ == '__main__':
    with tempfile.TemporaryDirectory(prefix='y700-i3-') as name:
        host(Path(name))
        if '--objects' in sys.argv:
            objects(Path(name))
