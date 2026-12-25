#!/usr/bin/env python3
# SPDX-License-Identifier: LicenseRef-MITNC-1.0
"""Stage just the Y700 WriteBooster delta after comparing the unmodified I KC."""
import argparse
import json
import os
from pathlib import Path
import shutil
import subprocess as sp
import tempfile
import tomllib

HERE = Path(__file__).resolve().parent
ROOT = HERE.parent
BASE = ROOT/'y700-macos'
UFS = Path('drivers/soc/ufs')


def stage(tmp):
    disk = shutil.copytree(BASE/UFS, tmp/UFS)
    for path in ('boot', 'drivers/common', 'tools'):
        (tmp/path).symlink_to(BASE/path, target_is_directory=True)
    sp.run(['git', 'apply', '--no-index', '--whitespace=error', HERE/'wb.patch'], cwd=disk, check=True)
    for name in ('WriteBooster.h', 'HostWriteBooster.inc', 'tests/write_booster.cpp', 'tests/worker.inc'):
        shutil.copyfile(HERE/name, disk/name)
    # The upstream patch also touches GPT, OTA and internal storage. This port
    # adds a query section and a wakeup on slot release. Keep the write paths byte-exact.
    start, end = '// Query request: 0x03', '// ---- Command slots'
    before = (BASE/UFS/'RootCommands.h').read_text()
    after = (disk/'RootCommands.h').read_text()
    assert before[:before.index(start)] == after[:after.index('#ifndef NATIVE_UFS_DATA_WRITES')]
    tail = after[after.index(end):]
    hook = '    hostWbKickLocked ();\n'
    assert tail.count(hook) == 1 and before[before.index(end):] == tail.replace(hook, '')
    for name in ('RootLayout.h', 'RootUnmap.h', 'UfsCpuQos.h'):
        assert (BASE/UFS/name).read_bytes() == (disk/name).read_bytes()
    return disk


def models(tmp, disk):
    recipes = tomllib.loads((BASE/'tests/host-tests.toml').read_text())['test']
    for test in recipes:
        if test['name'].startswith('ufs-'):
            sp.run(['bash', '-euc', test['run']], env=dict(os.environ, OUT=str(tmp)), cwd=tmp, check=True)
            print('PASS', test['name'])
    for persistent in (0, 1):
        sp.run(['c++', '-std=c++17', '-pthread', '-O1', '-Wall', '-Wextra', '-Werror', '-fsanitize=address,undefined',
                '-fno-sanitize-recover=all', f'-DNATIVE_UFS_DATA_WRITES={persistent}', '-I', disk,
                disk/'tests/write_booster.cpp', '-o', tmp/'wb'], check=True)
        sp.run([tmp/'wb'], check=True)


def compile_driver(tmp, disk, persistent):
    headers = Path(sp.check_output(['xcrun', '--show-sdk-path'], text=True).strip()) / (
        'System/Library/Frameworks/Kernel.framework/Headers')
    # Same SDK compatibility declarations as y700_peripherals/energy.py.
    source = disk/'NativeUfs.cpp'
    compat = tmp/'KernelWait.h'
    compat.write_text('#include <kern/sched_prim.h>\nextern "C" kern_return_t clear_wait(thread_t, wait_result_t);\n')
    text = source.read_text()
    assert text.count('#include <libkern/crypto/sha2.h>') == text.lower().count('sha2') == 1
    unit = tmp/'NativeUfs.cpp'
    unit.write_text(text.replace('#include <libkern/crypto/sha2.h>', ''))
    obj = tmp/('NativeUfs.o' if persistent else 'NativeUfsReadOnly.o')
    args = ['/usr/bin/clang++', '-target', 'arm64e-apple-macosx26.0', '-std=c++17', '-mkernel',
            '-fapple-kext', '-fno-c++-static-destructors', '-O2', '-ffreestanding', '-ffixed-x18',
            '-mno-red-zone', '-fno-jump-tables', '-mgeneral-regs-only', '-fno-exceptions', '-fno-rtti',
            '-fno-builtin', '-fno-stack-protector', '-DKERNEL', '-DKERNEL_PRIVATE', '-DKERNEL_EXTENSION',
            '-DAPPLE', '-D__APPLE_API_PRIVATE', '-D__APPLE_API_UNSTABLE', '-Wno-sign-conversion',
            '-isystem', headers, '-include', ROOT/'y700_dp/KernelTarget.h', '-include', compat,
            '-I', disk, '-DSM8750_KEXT_NAME="NativeUfs"']
    if persistent:
        args.append('-DNATIVE_UFS_DATA_WRITES=1')
    for path in sorted((BASE/'drivers/common').glob('*/')):
        args.extend(['-I', path])
    sp.run([*args, '-c', unit, '-o', obj], check=True)
    assert 'arm64e' in sp.check_output(['file', obj], text=True)
    data = obj.read_bytes()
    assert b'UfsWbSummary' in data and b'native-ufs-wb' in data and b'___chkstk_darwin' not in data
    assert b'native_ufs_esp_' not in data and b'elden_esp_rw_lease' not in data
    print('PASS NativeUfs arm64e, persistent =', persistent)
    return obj


def install(w):
    from additions import check_calls
    from energy import abi
    dst = w/'persistent-kexts/NativeUfs/NativeUfs.o'
    assert dst.is_file() and dst.resolve() == dst and dst.stat().st_nlink == 1
    assert w.resolve() != (ROOT.parent/'work').resolve()
    assert json.loads(dst.with_name('objects.json').read_text()).count(
        '/build/persistent-kexts/NativeUfs/NativeUfs.o') == 1
    with tempfile.TemporaryDirectory(dir=w) as folder:
        tmp = Path(folder)
        obj = compile_driver(tmp, stage(tmp), True)
        check_calls(obj)
        exports, auth = abi(dst)
        candidate, targets = abi(obj)
        assert exports == candidate, exports ^ candidate
        assert auth == targets, (auth-targets, targets-auth)
        print('PASS UFS ABI', len(exports), 'exports,', sum(auth.values()), 'authenticated targets')
        obj.replace(dst)


if __name__ == '__main__':
    if not __debug__:
        raise RuntimeError('assertions required')
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--kernel', action='store_true', help='also compile both arm64e variants on macOS')
    args = parser.parse_args()
    with tempfile.TemporaryDirectory() as folder:
        tmp = Path(folder).resolve()
        disk = stage(tmp)
        models(tmp, disk)
        if args.kernel:
            for mode in (False, True):
                compile_driver(tmp, disk, mode)
