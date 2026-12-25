#!/usr/bin/env python3
# SPDX-License-Identifier: BSD-2-Clause-Patent
"""Abort the updater without cleanup, remount its private FAT32 image read-only,
and run the local firmware's host-side reader and guard policy on surviving files.
Unmount still flushes the host filesystem. This cannot reproduce UFS cache loss.
"""
import hashlib
import json
from pathlib import Path
import re
import subprocess as sp
import sys
import tempfile
import uuid

from fat_image import OTA, blank_image, compile_transaction, mount_image, run

BOOT, PREV = 'BOOT.BIN', 'BOOT.PREV.BIN'


def sha(path):
    with path.open('rb') as f:
        h = hashlib.sha256()
        for chunk in iter(lambda: f.read(1 << 20), b''):
            h.update(chunk)
        return h.hexdigest()


def replay(exe, directory, expected, primary='valid', previous='valid'):
    for attempts, selection in enumerate(expected):
        result = json.loads(sp.check_output([exe, directory, str(attempts)]))
        if (result['attempts'],result['primary'],result['previous'],result['selected']) != (
                attempts,primary,previous,selection):
            raise RuntimeError(f'expected {selection}, got {result}')
        print('guard',json.dumps(result,sort_keys=True))


def exercise(scratch, images):
    updater = compile_transaction(scratch)
    reader = scratch/'firmware'
    run(sys.executable,'-B',OTA.parent/'y700_esp/firmware.py','--build',reader)
    old, new, prev = map(sha,images)
    if len({old,new,prev}) != 3:
        raise ValueError('expected distinct old, new and previous images')
    print('SHA256 old',old,'new',new,'previous',prev)
    # Before the first backup there is no PREV. Later stages use a distinct
    # third image so even a stale but loadable rollback is detected.
    for phase, primary, backup, temps in (
        ('staged',old,None,{'YT':new}),
        ('backupStaged',old,prev,{'YT':new,'YB':old}),
        ('backupReplaced',old,old,{'YT':new}),
        ('primaryReplaced',new,old,{}),
        ('restoreStaged',new,old,{'YT':old}),
    ):
        image, point = blank_image(scratch)
        fixture = point/('fixture-'+str(uuid.uuid4()))
        folder = fixture/'EFI/DARWIN'
        with mount_image(image,point,False):
            status = sp.run([updater,'crash-'+phase,fixture,*images]).returncode
            if status != 86:
                raise RuntimeError(f'{phase} did not exit at checkpoint, got {status}')
        run('/sbin/fsck_msdos','-n',image)
        with mount_image(image,point,True):
            files = {x.name for x in folder.iterdir()}
            names = {BOOT,'IDENTITY.BIN'} | ({PREV} if backup else set())
            if not names <= files or sha(folder/BOOT) != primary or (backup and sha(folder/PREV) != backup):
                raise RuntimeError(f'wrong live contents after {phase}')
            # Raw FAT enumeration also exposes macOS AppleDouble metadata.
            # Match the header and the file it describes, not just a prefix.
            sidecars = set()
            for x in files:
                if x.startswith('._') and x[2:] in files:
                    with (folder/x).open('rb') as f:
                        if f.read(4) == bytes.fromhex('00051607'):
                            sidecars.add(x)
            extra = files - names - sidecars
            if (len(extra) != len(temps) or any(not re.fullmatch(r'Y[BT][0-9A-F]{6}\.TMP',x) for x in extra)
                    or {x[:2]:sha(folder/x) for x in extra} != temps):
                raise RuntimeError(f'wrong staging files after {phase}: {extra}')
            print(phase,'primary',primary,'previous',backup,'staging',sorted(extra),'AppleDouble',len(sidecars))
            fallback = PREV if backup else 'paused'
            replay(reader,folder,[BOOT,BOOT,fallback,fallback,'paused'],previous='valid' if backup else 'missing')
        run('/sbin/fsck_msdos','-n',image)
        point.rmdir()
        image.unlink()
        print('PASS process exit and FAT32 read-only boot replay',phase)
    updater.unlink()
    reader.unlink()
    scratch.rmdir()
    print('PASS 5 abrupt exits without Swift cleanup, 10 FAT checks, 25 boot decisions')


if __name__ == '__main__':
    if len(sys.argv) != 4:
        raise SystemExit('usage: powercut.py OLD_BOOT NEW_BOOT DISTINCT_PREV')
    scratch = Path(tempfile.mkdtemp(prefix='y700-powercut-')).resolve()
    print(scratch,flush=True)
    exercise(scratch,[Path(x) for x in sys.argv[1:]])
