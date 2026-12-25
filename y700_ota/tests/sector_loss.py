#!/usr/bin/env python3
# SPDX-License-Identifier: BSD-2-Clause-Patent
"""Logical 4 KiB loss on disposable file copies, never a disk or live volume."""
from pathlib import Path
from contextlib import contextmanager
import shutil
import struct
import subprocess as sp
import sys
import tempfile

from powercut import BOOT, PREV, OTA, replay, run, sha


@contextmanager
def lose_block(path, offset, trusted, tool):
    if offset % 4096:
        raise ValueError('unaligned block')
    with path.open('r+b') as f:
        size = path.stat().st_size
        f.seek(offset)
        saved = f.read(4096)
        if len(saved) != 4096 or not any(saved):
            raise ValueError('expected a nonempty 4 KiB block')
        f.seek(offset)
        f.write(bytes(4096))
        f.flush()
        try:
            if path.stat().st_size != size or sha(path) == trusted:
                raise RuntimeError('sector loss not injected')
            print(path.name,'sector lost at offset',offset)
            check = sp.run([tool,'verify',path,'--expected-sha256',trusted],capture_output=True,text=True)
            if check.returncode <= 0 or 'sha-256' not in check.stderr.lower():
                raise RuntimeError('unexpected verifier response: '+check.stderr)
            print('trusted verifier refused this copy',check.stderr.strip())
            yield
        finally:
            f.seek(offset)
            f.write(saved)
            f.flush()


def adt_block(path):
    with path.open('rb') as f:
        kc, tree = struct.unpack('<2I', f.read(8))
        start = 1040 + kc
        f.seek(start)
        at = f.read(tree).index(b'PackedRAMDisk\0')
        offset = (start + at) // 4096 * 4096
        if offset < start or offset+4096 > start+tree:
            raise ValueError('need an isolated ADT block')
        return offset


def exercise(folder, old, new, tool):
    reader = folder/'reader'
    run(sys.executable,'-B',OTA.parent/'y700_esp/firmware.py','--build',reader)
    primary, backup = folder/BOOT, folder/PREV
    trusted = sha(new)
    if sha(old) == trusted:
        raise ValueError('need distinct images')
    shutil.copyfile(old,backup)
    print('Missing primary')
    replay(reader,folder,[PREV],primary='missing')
    shutil.copyfile(new,primary)
    run(tool,'verify',primary,'--expected-sha256',trusted)
    with primary.open('rb') as f:
        kc, tree, ramdisk, trust = struct.unpack('<4I',f.read(16))
        start = 1040+kc+tree
        if start+ramdisk+trust != new.stat().st_size:
            raise ValueError('unexpected image')
        # Find a nonempty sector wholly inside the ramdisk, away from its header.
        block = (start+ramdisk//2)//4096*4096
        while block+4096 <= start+ramdisk:
            f.seek(block)
            if any(f.read(4096)):
                break
            block += 4096
        else:
            raise ValueError('no nonempty data sector')
    for label,offset in [('header',0),('ADT memory map',adt_block(primary))]:
        print(label)
        with lose_block(primary, offset, trusted, tool):
            replay(reader,folder,[PREV],primary='invalid')
    print('Payload')
    with lose_block(primary, block, trusted, tool):
        # Parser acceptance alone cannot identify payload loss.
        replay(reader,folder,[BOOT,BOOT,PREV,PREV,'paused'])
    print('Damaged PREV ADT, then both ADTs damaged')
    with lose_block(backup, adt_block(backup), sha(old), tool):
        replay(reader,folder,[BOOT,BOOT,'failed','failed','paused'],previous='invalid')
        with lose_block(primary, adt_block(primary), trusted, tool):
            replay(reader,folder,['failed','failed','failed','failed','paused'],primary='invalid',previous='invalid')
    if sha(primary) != trusted or sha(backup) != sha(old):
        raise RuntimeError('unexpected fixture state')
    print('PASS 4 KiB loss: missing, header, ADT, payload, invalid PREV, both ADTs damaged')


if __name__ == '__main__':
    if len(sys.argv) != 4:
        raise SystemExit('usage: sector_loss.py PREVIOUS NEW LOCAL_OTA_TOOL')
    with tempfile.TemporaryDirectory(prefix='pk-sector-') as tmp:
        exercise(Path(tmp), *(Path(x).resolve() for x in sys.argv[1:]))
