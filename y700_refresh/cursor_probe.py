# SPDX-License-Identifier: LicenseRef-MITNC-1.0
"""F1.3 read-only internal cursor diagnostics. Apply after E and f11.py."""
import hashlib
import json
from pathlib import Path
import re
import runpy
import shutil
import struct
import tempfile

HERE = Path(__file__).resolve().parent
ROOT = HERE.parent
GOP_SHA = '601ff6b7b2cfec79109daf93d607c0a11d8000dd0fcc7f7c13d820a095166112'
LAYERS = '__ZN16NativeGopDisplay10noteLayersERKN10gopcompose10SwapLayersEj'
FLIP = ('__ZN16NativeGopDisplay7dpuFlipEP9IOSurfaceP20Sm8750DpuFlipRequestb'
        'PKN10gopcompose12BaseGeometryEbS1_PKNS4_7OverlayEPKNS4_4RectE')
helpers = runpy.run_path(str(HERE / 'f11.py'))
checked, output, relocs = (helpers[k] for k in ('checked', 'output', 'relocs'))


def retarget(gop, av):
    # The original guarded trace registration keeps its order and ownership.
    # Both paths back to the boot framebuffer use the same dpuFlip ABI.
    expected = relocs(gop)
    calls = {0x1a40: 'y700_cursor_register', 0x7b70: 'y700_cursor_layers', 0xd34c: 'y700_cursor_flip'}
    originals = {0x1a40: '_sysctl_register_oid', 0x7b70: LAYERS, 0xd34c: FLIP,
                 0xca0c: FLIP, 0xd950: FLIP}
    for pc, name in originals.items():
        match = [f'{pc:016x}', 'ARM64_RELOC_BRANCH26', name]
        checked(expected.count(match) == 1, f'GOP cursor call at {pc:#x}')
        expected[expected.index(match)][2] = '_' + calls.get(pc, 'y700_cursor_flip')
    av['patch'](gop, GOP_SHA, {}, calls)
    # Reuse the same undefined symbol for all three flip call sites.
    data = bytearray(gop.read_bytes())
    section = dict(av['commands'](data))[0x19] + 72
    start, count = struct.unpack_from('<II', data, section + 56)
    branches = {}
    for pos in range(start, start + count * 8, 8):
        pc, info = struct.unpack_from('<II', data, pos)
        if info >> 24 == 0x2d:
            branches[pc] = pos + 4
    for pc in (0xca0c, 0xd950):
        a, b = branches[pc], branches[0xd34c]
        data[a:a+4] = data[b:b+4]
    gop.write_bytes(data)
    checked(relocs(gop) == expected, 'unexpected GOP relocation change')


def apply(w, k):
    w, k = Path(w).resolve(), Path(k).resolve()
    module = k / 'NativeGopDisplay'
    checked(k == w / 'native-kexts' and module.resolve() == module and
            w != (ROOT.parent / 'work').resolve(), 'use an isolated overlay staging tree')
    obj, extra = 'NativeGopDisplay.o', 'Y700CursorProbe.o'
    manifest = module / 'objects.json'
    entries = json.loads(manifest.read_text())
    prefix = '/build/native-kexts/NativeGopDisplay/'
    checked(prefix + extra not in entries and not (module / extra).exists(), 'duplicate cursor probe')
    checked(entries.count(prefix + obj) == 1 and entries.count(prefix + 'Y700RefreshGop.o') == 1 and
            hashlib.sha256((module / obj).read_bytes()).hexdigest() == GOP_SHA,
            'unexpected internal GOP object or missing E refresh overlay')
    av = runpy.run_path(str(ROOT / 'y700_av/build.py'))
    additions = runpy.run_path(str(ROOT / 'y700_peripherals/additions.py'))
    with tempfile.TemporaryDirectory(dir=w, prefix='cursor-') as tmp:
        gop, probe = Path(tmp) / obj, Path(tmp) / extra
        shutil.copyfile(module / obj, gop)
        additions['sdk'](HERE / 'cursor_probe.cpp', probe)
        asm = output('llvm-objdump', '-d', probe)
        checked(additions['check_calls'](probe) == {'26663'} and
                re.search(r'movk\s+x\d+, #56137, lsl #48\s+\w+: \w+\s+pacda', asm) and
                re.search(r'mov\s+x17, #3630\s+\w+: \w+\s+pacia', asm),
                'sysctl kernel PAC mismatch')
        checked(helpers['undefined'](probe) - helpers['undefined'](gop) == {LAYERS, FLIP}
                and {LAYERS, FLIP} <= set(output('llvm-nm', '-g', gop).split()),
                'unexpected cursor dependencies')
        targets = [r[2] for r in relocs(probe) if r[1] == 'ARM64_RELOC_BRANCH26']
        checked(targets.count(LAYERS) == targets.count(FLIP) == 1 and
                b'__mod_init_func' not in probe.read_bytes(), 'unexpected cursor forwarding')
        retarget(gop, av)
        staged = Path(tmp) / manifest.name
        staged.write_text(json.dumps(entries + [prefix + extra]))
        for item in (probe, gop, staged):
            item.replace(module / item.name)
    print('PASS internal GOP cursor probe: verified PAC, imports, dispatch and machdep.y700_cursor_path')
