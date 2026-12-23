#!/usr/bin/env python3
# SPDX-License-Identifier: LicenseRef-MITNC-1.0
"""Run with ../bin/python3 -B y700_refresh/test_cursor_probe.py from latest."""
import os
from pathlib import Path
import runpy
import shutil
import subprocess as sp
import tempfile
from cursor_probe import HERE, ROOT, apply


def check(w):
    host = w / 'test_cursor_probe'
    sp.run(['xcrun', 'clang++', '-std=c++17', '-O2', '-Wall', '-Wextra', '-Werror',
            '-fsanitize=address,undefined', '-fno-sanitize-recover=all',
            HERE / 'test_cursor_probe.cpp', '-o', host], check=True)
    sp.run([host], check=True)
    os.environ['PATH'] = str(ROOT.parent / 'bin') + os.pathsep + os.environ['PATH']
    k = w / 'native-kexts'
    for module in ('Sm8750Dpu', 'NativeGopDisplay'):
        shutil.copytree(ROOT.parent / 'work/native-kexts' / module, k / module)
    refresh = runpy.run_path(str(HERE / 'build.py'))
    refresh['display'].k = k
    refresh['apply_refresh_overlay']()
    gop = k / 'NativeGopDisplay'
    obj = gop / 'NativeGopDisplay.o'
    original = obj.read_bytes()
    def reject(reason):
        try:
            apply(w, k)
        except ValueError as exc:
            assert reason in str(exc), exc
        else:
            raise AssertionError(reason)
    obj.write_bytes(original + b'!')
    reject('unexpected internal GOP')
    obj.write_bytes(original)
    baseline = {p: p.read_bytes() for p in k.rglob('*.o') if p != obj}
    apply(w, k)
    reject('duplicate cursor probe')
    assert all(p.read_bytes() == data for p, data in baseline.items())
    assert (gop / 'objects.json').read_text().count('Y700CursorProbe.o') == 1
    print('PASS pinned input, single install, all other objects unchanged')


if __name__ == '__main__':
    with tempfile.TemporaryDirectory(dir='/private/tmp', prefix='cursor-test-') as tmp:
        check(Path(tmp))
