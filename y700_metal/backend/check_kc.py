# SPDX-License-Identifier: LicenseRef-MITNC-1.0
"""Read only the KC in a local combined ZIP or BOOT.BIN. No unpacked image files."""
import hashlib
import struct
import sys
from pathlib import Path
from zipfile import ZipFile

SIZES = ((0, 24), (16, 8), (32, 8), (8, 0), (3104, 8), (16, 0), (0, 8),
         (0, 16), (80, 0), (80, 80), (8, 8), (8, 0), (8, 16), (16, 0),
         (0, 64), (16, 8), (16, 8))
U = struct.unpack_from


def read_kc(stream):
    header = stream.read(1040)
    size, = U('<I', header)
    if len(header) != 1040 or not (32 <= size <= 512 << 20):
        raise ValueError('Unexpected BOOT.BIN header')
    kc = stream.read(size)
    if len(kc) != size:
        raise ValueError('Truncated BOOT.BIN')
    return kc


def commands(kc, off):
    magic, = U('<I', kc, off)
    if magic != 0xfeedfacf:
        raise ValueError('Expected 64-bit Mach-O')
    count, size = U('<II', kc, off + 16)
    cursor = off + 32
    end = cursor + size
    for _ in range(count):
        cmd, step = U('<II', kc, cursor)
        if step < 8 or cursor + step > end or end > len(kc):
            raise ValueError('Truncated load command')
        yield cmd, cursor
        cursor += step


def inspect(kc):
    matches = []
    for cmd, cursor in commands(kc, 0):
        if cmd != 0x80000035:  # LC_FILESET_ENTRY
            continue
        off, delta = U('<QI', kc, cursor + 16)
        name = kc[cursor+delta:cursor+delta+256].split(b'\0', 1)[0]
        if name.endswith(b'.Sm8750Gpu'):
            matches.append(off)
    entry, = matches
    dispatch = []
    chip = False
    code_hash = None
    for cmd, cursor in commands(kc, entry):
        if cmd != 0x19:  # LC_SEGMENT_64
            continue
        for section in range(U('<I', kc, cursor + 64)[0]):
            s = cursor + 72 + 80 * section
            name, segment = (v.rstrip(b'\0') for v in U('<16s16s', kc, s))
            n, at = U('<QI', kc, s + 40)
            if name == b'__text' and segment == b'__TEXT_EXEC':
                code_hash = hashlib.sha256(kc[at:at+n]).hexdigest()
            if name == b'__literal16':
                chip |= struct.pack('<I', 0x44050001) in kc[at:at+n]
            if name != b'__const':
                continue
            for p in range(at, at + n - 24 * len(SIZES) + 1, 8):
                action, scalar_in, need, scalar_out, give = U('<QIIII', kc, p)
                if not action or (scalar_in, need, scalar_out, give) != (0, 0, 0, 24):
                    continue
                if all(U('<QIIII', kc, p + i * 24) == (action, 0, a, 0, b)
                       for i, (a, b) in enumerate(SIZES)):
                    dispatch.append(p)
    if not code_hash or not chip or len(dispatch) != 1:
        raise ValueError(f'Failed Sm8750Gpu cross-check, chip={chip}, dispatch={dispatch}')
    print(f'Sm8750Gpu __text sha256={code_hash}')
    print(f'Y700 A830 chip literal 0x44050001, 17 dispatch records at KC offset {dispatch[0]}')


if __name__ == '__main__':
    path = Path(sys.argv[1]) if len(sys.argv) > 1 else (
        Path(__file__).resolve().parents[1] / 'inputs/h/EFI/DARWIN/BOOT.BIN')
    if path.suffix.lower() == '.zip':
        with ZipFile(path) as archive, archive.open('EFI/DARWIN/BOOT.BIN') as file:
            inspect(read_kc(file))
    else:
        with path.open('rb') as file:
            inspect(read_kc(file))
