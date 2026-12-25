# SPDX-License-Identifier: LicenseRef-MITNC-1.0
"""Compile the local UniXNU reader and replay a read-only DARWIN snapshot."""
import argparse
import json
from pathlib import Path
import subprocess as sp
import struct
import tempfile

HERE = Path(__file__).resolve().parent
BASE = HERE.parent/'y700-macos'
DARWIN = BASE/'boot/darwin'


def section(text, start, stop):
    offset = text.index(start)
    return text[offset:text.index(stop, offset)]


def compile_replay(tmp, out):
    header = (DARWIN/'Handoff.h').read_text()
    boot = (DARWIN/'DarwinBoot/DarwinBoot.c').read_text()
    bundle = (DARWIN/'DarwinBundle.c').read_text()
    memory = (DARWIN/'MemoryHandoff.inc').read_text()
    # Match tools/boot-stage-darwin.py, including the arm64e capability mask.
    readers = (section(header, 'struct boot_bundle {', '// A development RAM image')
               + section(boot, '#define WINDOW_SIZE', 'STATIC EFI_HANDLE')
               + section(boot, 'STATIC UINT32 U32', 'STATIC\nEFI_STATUS\nReadBootVideo')
               + section(boot, 'STATIC\nEFI_STATUS\nParseKernelHeader', 'STATIC\nBOOLEAN\nValidTrustCaches')
               + section(memory, 'static UINT8 *chosen_property(', 'static UINT8 *chosen_child_property(')
               + section(bundle, 'static EFI_STATUS ReadBundle(', 'EFI_STATUS DarwinReadBundle('))
    old = '(U32 (Data + Header + 8) != U32 (Data + 8))'
    new = '(((U32 (Data + Header + 8) ^ U32 (Data + 8)) & 0x00ffffff) != 0)'
    stage = (BASE/'tools/boot-stage-darwin.py').read_text()
    for before, after in ((old, new), ('!DarwinWindowSizeValid (*WindowSize)', '*WindowSize != mExpectedWindowSize')):
        if readers.count(before) != 1 or before not in stage or after not in stage:
            raise ValueError('review DarwinBoot parser staging')
        readers = readers.replace(before, after)
    loader = (DARWIN/'DarwinLoader.c').read_text()
    for branch in ('usedPrev ? DARWIN_PREV_BUNDLE_PATH : Request->KernelPath',
                   'boot_darwin_select_bundle(guard.boot_bin) == BOOT_DARWIN_USE_PREV',
                   '(VOID)boot_darwin_record_attempt(&guardIo, usedPrev ? 1 : 0)',
                   'if (!embedded && !usedPrev)', 'usedPrev = TRUE;\n        goto TryBundle;',
                   'if (!packed || seed == MAX_UINTN)', 'if (trust == MAX_UINTN)'):
        if loader.count(branch) != 1:
            raise ValueError('review DarwinLoader fallback')
    (tmp/'Readers.inc').write_text(readers)
    (tmp/'CheckTree.inc').write_text(
        section(loader, '    const UINT8 *adt = input->data', '    if (identity.Present) {')
        + section(loader, '    UINTN opos = 0, olen = 0;', '    refresh_seed(box, tree);'))
    if out.exists() or out.is_symlink():
        raise FileExistsError(out)
    sp.run(['cc', '-std=c11', '-O2', '-Wall', '-Wextra', '-Werror', '-I', tmp,
            HERE/'firmware.c', '-o', out], check=True)


def test(tmp, out):
    # A single mapped segment and entry PC. This file is never run.
    kc = bytearray(32 + 72 + 288)
    struct.pack_into('<8I', kc, 0, 0xfeedfacf, 0x100000c, 2, 2, 2, len(kc)-32, 0, 0)
    struct.pack_into('<II16xQQQQII', kc, 32, 0x19, 72, 0x4000, 4096, 0, len(kc), 5, 5)
    struct.pack_into('<4I256xQ', kc, 104, 5, 288, 6, 68, 0x4000)
    chosen = struct.pack('<32sI8s', b'name', 7, b'chosen\0')
    tree = struct.pack('<4I', 0, 1, 1, 0) + chosen
    mapped = (struct.pack('<4I', 0, 1, 1, 1) + chosen + struct.pack('<II32sI12s', 3, 0, b'name', 11, b'memory-map\0')
              + struct.pack('<32sI16x', b'PackedRAMDisk', 16) + struct.pack('<32sI16x', b'TrustCache', 16))

    def pack(adt, seed=b'', trust=b''):
        return struct.pack('<4I1024x', len(kc), len(adt), len(seed), len(trust)) + kc + adt + seed + trust

    image = pack(tree)
    header = image[:1040]
    primary, prev = 'BOOT.BIN', 'BOOT.PREV.BIN'
    folder = tmp/'EFI/DARWIN'
    folder.mkdir(parents=True)

    def check(attempts, chosen, boot, macos, first='valid', second='valid'):
        result = json.loads(sp.check_output([out, folder, str(attempts)]))
        expected = dict(attempts=attempts, primary=first, previous=second, selected=chosen,
                        boot_bin=boot, macos=macos)
        if result != expected:
            raise AssertionError((result, expected))

    check(0, 'unavailable', 0, 0, 'missing', 'missing')
    (folder/prev).write_bytes(image)
    check(0, prev, 2, 1, 'missing')
    for broken in (b'', image[:32], image[:-1], image+b'x', header+bytes(len(kc))+tree,
                   pack(bytes(len(tree))), pack(tree.replace(b'chosen', b'absent')), pack(tree+b'\0'),
                   pack(tree, seed=b'x'), pack(tree, trust=b'x'), pack(mapped.replace(b'Packed', b'broken'), seed=b'x'),
                   header[:16]+b'x'*1024+image[1040:]):
        (folder/primary).write_bytes(broken)
        check(0, prev, 2, 1, 'invalid')
    (folder/primary).write_bytes(pack(mapped, seed=b'x', trust=b'y'))
    for n in range(4):
        check(n, primary if n < 2 else prev, min(2, n+1), n+1)
    check(4, 'paused', 2, 4)
    (folder/prev).write_bytes(image[:1024])
    check(0, primary, 1, 1, 'valid', 'invalid')
    check(2, 'failed', 2, 3, 'valid', 'invalid')
    (folder/primary).write_bytes(b'')
    check(0, 'failed', 1, 1, 'invalid', 'invalid')
    (folder/prev).unlink()
    check(2, 'paused', 2, 2, 'invalid', 'missing')
    print('PASS firmware file selection, missing and truncated bundles, bad KC/ADT, payload slots and menu pause')


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('directory', nargs='?', type=Path, help='extracted EFI/DARWIN directory')
    parser.add_argument('--attempts', type=int, choices=range(5), default=0)
    parser.add_argument('--build', type=Path, help='new path for a reusable host executable')
    parser.add_argument('--test', action='store_true', help='test synthetic snapshots')
    args = parser.parse_args()
    if sum(map(bool, (args.directory, args.build, args.test))) != 1:
        parser.error('supply one snapshot directory, --test or --build PATH')
    with tempfile.TemporaryDirectory() as folder:
        tmp = Path(folder)
        out = args.build or tmp/'replay'
        compile_replay(tmp, out)
        if args.test:
            test(tmp, out)
        elif not args.build:
            sp.run([out, args.directory, str(args.attempts)], check=True)


if __name__ == '__main__':
    main()
