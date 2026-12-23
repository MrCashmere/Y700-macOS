#!/usr/bin/env python3
# SPDX-License-Identifier: LicenseRef-MITNC-1.0
"""Derive the I3 XNU source series and stage a separately approved full kernel."""
import argparse
from hashlib import file_digest, sha256
import os
from pathlib import Path
import runpy
import shutil
import struct
import subprocess
import tempfile

HERE = Path(__file__).resolve().parent
UPSTREAM = HERE.parent / 'y700-macos'
SERIES = Path('kernel/patches/xnu-12377.121.6')
PATCH = HERE / 'arm64-y700-cpuidle.patch'
KERNEL = Path('builder/out/k27/kernel.macho')
ORIGINAL = HERE.parents[1] / 'work' / KERNEL
E_KERNEL = 'bc49a2af8b7c08b1484fe58ce298a040d37a82d66e727ba7beb18de5484a67af'
E_KC = '80216e05e1360dead2aa896c4c300987b4eb428ffa38a4eeabdd517585cd3df7'
E_INPUTS = 'ba1d5525e157916ce076bd980e1edf4aaf9311c3b081dd12e956fd77d28a493d'
I3_INPUTS = 'b635c19397e8ab07972188f756a729f670e9535d6f5bfc24c9ebb7a7ba70af1d'
RECORDS = (b'irq8 %llu\n', b'ddr1 %u', b'core3 %llu')


def require(condition, reason):
    if not condition:
        raise ValueError(reason)


def digest(path):
    with path.open('rb') as f:
        return file_digest(f, 'sha256').hexdigest()


def version(tree):
    return runpy.run_path(str(tree / 'tools/build'))['kernel_version']()


def derive(dest):
    """Construct a new, private build root. tools/build enumerates inputs with git ls-files."""
    dest = Path(dest).resolve()
    require(not dest.exists() and not dest.is_relative_to(UPSTREAM), 'need a new external directory')
    require(version(UPSTREAM) == E_INPUTS, 'unexpected upstream kernel inputs')
    require(digest(PATCH) == '19db4bab40046717d9e4a3c616d9b15bea1bf2488ff63b40773edc520736e710',
            'unexpected I3 patch')
    shutil.copytree(UPSTREAM, dest, ignore=shutil.ignore_patterns('.git', '__pycache__', 'out', 'cache'))
    subprocess.run(['git', 'init', '-q', dest], check=True)
    require(version(dest) == E_INPUTS, 'kernel inputs changed during copy')
    series = dest / SERIES / 'series'
    require(series.read_bytes().endswith(b'\n'), 'unterminated series')
    for item in (PATCH, PATCH.with_suffix('.patch.license')):
        shutil.copyfile(item, series.parent / 'local' / item.name)
    with series.open('a') as f:
        f.write('local/' + PATCH.name + '\n')
    key = version(dest)
    require(key == I3_INPUTS, 'unexpected derived kernel inputs ' + key)
    print('I3 kernel.inputs.sha256', key)


def stage_after_reference(work, base):
    """Only for combined and only after the stock reference KC has linked exactly."""
    build = os.getenv('Y700_I3_BUILD')
    approved = os.getenv('Y700_I3_SHA256')
    work = Path(work).resolve()
    target = work / KERNEL
    require(target.resolve() == target and not target.samefile(ORIGINAL), 'need a private kernel copy')
    require(digest(target) == E_KERNEL, 'unexpected E kernel')
    if build is None and approved is None:
        print('I3 XNU not supplied; retaining the E kernel')
        return False
    require(build and approved and Path(build).is_absolute(), 'need Y700_I3_BUILD and Y700_I3_SHA256')
    require(sha256(base).hexdigest() == E_KC and digest(work / 'kernelcollection-persistent.bin') == E_KC,
            'E reference KC is missing or changed')
    source = Path(build) / KERNEL
    require(source.with_name('kernel.inputs.sha256').read_text().strip() == I3_INPUTS,
            'wrong kernel build inputs')
    data = source.read_bytes()
    require(sha256(data).hexdigest() == approved, 'unapproved kernel digest')
    require(data[:16] == struct.pack('<4I', 0xfeedfacf, 0x100000c, 0x80000002, 2),
            'expected arm64e MH_EXECUTE')
    for marker in (b'Darwin Kernel Version 25.5.0:', b'onepluspad-2pro-macos-0.14.0/xnu-12377.121.6',
                   b'_sm8750_cpuidle_format\0', *RECORDS):
        require(marker in data, 'missing kernel marker ' + repr(marker))
    with tempfile.TemporaryDirectory(dir=target.parent) as tmp:
        new = Path(tmp) / 'kernel.macho'
        new.write_bytes(data)
        new.replace(target)
    print('I3 XNU staged', approved)
    return True


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description='Prepare a new downstream tools/build tree')
    parser.add_argument('destination', type=Path)
    derive(parser.parse_args().destination)
