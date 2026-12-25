# SPDX-License-Identifier: LicenseRef-MITNC-1.0
"""Stage the 26C62 USB backport only after the E reference has matched."""
import json
import os
from pathlib import Path
import shutil
import subprocess as sp
import sys
import tempfile

HERE = Path(__file__).resolve().parent
BASE = HERE.parent / 'y700-macos'
HOST = Path('drivers/soc/usb/host')
PLATFORM = Path('drivers/common/platform')
KEEP = Path('kernel/config/desktop-kc-keep.txt')
ABI = HOST / 'tooling/k27/xhci-abi.py'
CLOCK = 'com.apple.driver.AppleAudioClockLibs'
AUDIO = 'com.apple.driver.AppleUSBAudio'
ROOTS = {AUDIO, 'com.apple.driver.AppleUSBTopCaseDriver', 'com.apple.driver.AppleHIDKeyboard',
         'com.apple.driver.usb.AppleUSBHostiOSDevice', 'com.apple.driver.usb.cdc.acm'}
REQUIRED = ROOTS | {CLOCK, 'com.apple.driver.usb.serial', 'com.apple.iokit.IOAudioFamily'}


def stage(tree):
    tree.mkdir()
    for path in (KEEP, ABI, PLATFORM/'ARMPlatformStandIn.cpp', PLATFORM/'ARMPlatformStandIn.json',
                 HOST/'Sm8750XhciHost/Sm8750XhciHost.cpp', HOST/'Sm8750XhciHost/Reg64.h',
                 HOST/'data/usb-xhci/abi-26C62-mac17j.json'):
        (tree/path).parent.mkdir(parents=True, exist_ok=True)
        shutil.copyfile(BASE/path, tree/path)
    sp.run(['git', 'apply', '--whitespace=error', HERE/'usb-accessories.patch'], cwd=tree, check=True)
    (tree/'tools').symlink_to(BASE/'tools', target_is_directory=True)
    old = (BASE/KEEP).read_text().split()
    new = (tree/KEEP).read_text().split()
    if set(new)-set(old) != ROOTS or [n for n in new if n not in ROOTS] != old or len(new) != len(old)+5:
        raise ValueError('unexpected USB retention delta')
    sp.run([sys.executable, '-B', tree/ABI, 'self-test'], check=True)


def build(work):
    tree = work/'accessories'
    stage(tree)
    k = work/'native-kexts'
    sdk = Path(sp.check_output(['xcrun', '--show-sdk-path'], text=True).strip())
    target = 'arm64e-apple-macosx26.0'
    flags = ['-target', target, '-std=c++17', '-mkernel', '-fapple-kext',
             '-fno-c++-static-destructors', '-O2', '-ffreestanding', '-ffixed-x18', '-mno-red-zone',
             '-fno-jump-tables', '-fno-exceptions', '-fno-rtti', '-mgeneral-regs-only', '-fno-builtin',
             '-fno-stack-protector', '-DKERNEL', '-DKERNEL_PRIVATE', '-DKERNEL_BUILD',
             '-D__APPLE_API_PRIVATE', '-D__APPLE_API_UNSTABLE', '-D__APPLE_API_OBSOLETE',
             '-isystem', sdk/'System/Library/Frameworks/Kernel.framework/Headers',
             '-include', HERE.parent/'y700_dp/KernelTarget.h']
    manifest = k/'ARMPlatformStandIn.json'
    spec = json.loads(manifest.read_text())
    expected = json.loads((tree/PLATFORM/manifest.name).read_text())['stands_in_for']
    spec['stands_in_for'].remove(CLOCK)
    if spec['stands_in_for'] != expected:
        raise ValueError('unexpected platform providers')
    obj = k/'ARMPlatformStandIn/ARMPlatformStandIn.o'
    sp.run(['/usr/bin/clang++', *flags, '-c', tree/PLATFORM/'ARMPlatformStandIn.cpp', '-o', obj], check=True)
    manifest.write_text(json.dumps(spec))
    out = k/'Sm8750XhciHost'
    xhci, thunks = out/'Sm8750XhciHost.o', out/'xhci-thunks.o'
    donor = work/'driver-inputs/desktop_collection.bin'
    tool = [sys.executable, '-B', tree/ABI]
    sp.run([*tool, 'check-kc', donor], check=True)
    sp.run([*tool, 'header', '--out', out], check=True)
    sp.run(['/usr/bin/clang++', *flags, '-I', out, '-c', tree/HOST/'Sm8750XhciHost/Sm8750XhciHost.cpp',
            '-o', xhci], check=True)
    sp.run([*tool, 'thunks', xhci, '--out', out], check=True)
    sp.run(['/usr/bin/clang', '-target', target, '-c', out/'xhci-thunks.S', '-o', thunks], check=True)
    sp.run([*tool, 'check-object', xhci, '--thunks', thunks], check=True)
    sp.run([*tool, 'check-imports', donor, '--objects', xhci, thunks, '--descriptor', k/'Sm8750XhciHost.json'],
           check=True)
    return tree


def check(rows):
    bundles = {}
    for row in rows:
        name = row['CFBundleIdentifier']
        if name not in REQUIRED:
            continue
        if name in bundles:
            raise ValueError(f'duplicate USB executable: {name}')
        bundles[name] = row
    missing = {n for n in REQUIRED if not bundles.get(n, {}).get('_PrelinkExecutableLoadAddr')}
    if missing:
        raise ValueError(f'missing USB executables: {sorted(missing)}')
    if CLOCK not in bundles[AUDIO].get('OSBundleLibraries', {}):
        raise ValueError('USB audio must use the Apple clock library')
    print('PASS USB accessories, serial and USB audio with Apple clock provider')


def test_link(work):
    python = os.environ.get('Y700_UNICORN_PYTHON', sys.executable)
    sp.run([python, '-B', work/'accessories'/HOST/'tests/isochronous_completion.py',
            work/'kernelcollection-persistent.bin'], check=True)


if __name__ == '__main__':
    with tempfile.TemporaryDirectory() as tmp:
        stage(Path(tmp)/'accessories')
