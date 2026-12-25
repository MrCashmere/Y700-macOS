#!/usr/bin/env python3
# SPDX-License-Identifier: BSD-2-Clause-Patent
"""Exercise actual update and restore on a new temporary 1 GiB FAT image only."""
from contextlib import contextmanager
import os
from pathlib import Path
import plistlib
import re
import subprocess as sp
import sys
import tempfile
import uuid

HERE = Path(__file__).resolve().parent
OTA = HERE.parent


def run(*args):
    sp.run(args, check=True)


def plist(*args):
    return plistlib.loads(sp.check_output(args))


def compile_transaction(scratch):
    exe = scratch/'transaction'
    run('xcrun', 'swiftc', '-O', '-target', 'arm64-apple-macos14.0', '-framework', 'CryptoKit', '-lz',
        OTA/'Bundle.swift', OTA/'Transaction.swift', HERE/'Fixture.swift', HERE/'volume/main.swift', '-o', exe)
    return exe


def blank_image(scratch):
    image = scratch/'test.img'
    point = scratch/'volume'
    point.mkdir()
    with image.open('xb') as blank:
        blank.truncate(1 << 30)
    # hdiutil presents raw images in this VM with 512-byte sectors. Use 4 KiB clusters.
    run('/sbin/newfs_msdos', '-F', '32', '-S', '512', '-P', '4096', '-c', '8', '-s', '2097152',
        '-u', '63', '-h', '255', '-o', '0', '-v', 'Y7TEST', image)
    return image, point


@contextmanager
def mount_image(image, point, readonly):
    info = plist('/usr/bin/hdiutil', 'attach', '-nomount', '-plist', '-imagekey', 'diskimage-class=CRawDiskImage',
                 *(['-readonly'] if readonly else []), image)
    entity, = info['system-entities']
    device = entity['dev-entry']
    if not re.fullmatch('/dev/disk[0-9]+', device):
        raise RuntimeError('unexpected disk image response')
    try:
        def inspect():
            return plist('/usr/sbin/diskutil', 'info', '-plist', device)
        props = inspect()
        if (props['VirtualOrPhysical'] != 'Virtual' or props['BusProtocol'] != 'Disk Image' or
                props['Size'] != 1 << 30 or props['VolumeName'] != 'Y7TEST' or props['FilesystemType'] != 'msdos'):
            raise RuntimeError('not the temporary FAT image')
        run('/usr/sbin/diskutil', 'mount', *(['readOnly'] if readonly else []), '-mountPoint', point, device)
        try:
            if (not os.path.ismount(point) or inspect()['MountPoint'] != str(point) or
                    bool(os.statvfs(point).f_flag & os.ST_RDONLY) != readonly):
                raise RuntimeError('wrong mount')
            yield
        finally:
            run('/usr/sbin/diskutil', 'unmount', device)
    finally:
        run('/usr/bin/hdiutil', 'detach', device)


def exercise(scratch, images):
    exe = compile_transaction(scratch)
    image, point = blank_image(scratch)
    fixture = point/('fixture-'+str(uuid.uuid4()))
    phases = ('interrupt', 'after-interrupt', 'apply', 'verify', 'restore', 'final',
              'truncate-and-interrupt', 'after-rollback-interrupt', 'retry-rollback', 'final',
              'missing', 'final', 'empty', 'final', 'invalid-backup', 'final')
    for phase in phases:
        readonly = phase in ('after-interrupt', 'verify', 'after-rollback-interrupt', 'final')
        with mount_image(image, point, readonly):
            run(exe, phase, fixture, *images)
        run('/sbin/fsck_msdos', '-n', image)
    print('PASS FAT32 interrupted update and rollback, retry, missing/empty primary, damaged PREV,',
          len(phases), 'mounts and offline checks')


if __name__ == '__main__':
    if len(sys.argv) != 3:
        raise SystemExit('usage: fat_image.py safe/EFI/DARWIN/BOOT.BIN full/EFI/DARWIN/BOOT.BIN')
    scratch = Path(tempfile.mkdtemp(prefix='y700-fat-test-')).resolve()
    print(scratch, flush=True)
    exercise(scratch, sys.argv[1:])
    # Never recursively remove a directory that could contain a failed mount.
    (scratch/'volume').rmdir()
    (scratch/'test.img').unlink()
    (scratch/'transaction').unlink()
    scratch.rmdir()
