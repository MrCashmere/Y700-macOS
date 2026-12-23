# SPDX-License-Identifier: LicenseRef-MITNC-1.0
"""Display I3 for F1.1, after the unmodified E reference comparison."""
import hashlib
import json
from pathlib import Path
import re
import runpy
import shutil
import struct
import subprocess as sp
import tempfile

HERE = Path(__file__).resolve().parent
ROOT = HERE.parent
# Includes Y700Board and the geometry specialization in y700_display/build_display.py.
FLIP_SHA = '31126670c64c95d9fef909c67b7a50ef967ef012ba644962be1a67353f884841'
STATE = {'__ZN9sm8750dpu12_GLOBAL__N_1' + s for s in ('3gHwE', '8gServingE', '9gVsyncSeqE')}


def checked(ok, message):
    if not ok:
        raise ValueError(message)


def output(*cmd):
    return sp.check_output(cmd, text=True)


def derive(tmp):
    folder = tmp / 'y700_refresh'
    folder.mkdir()
    source = folder / 'dpu_refresh.cpp'
    shutil.copyfile(HERE / source.name, source)
    sp.run(['git', 'apply', '--whitespace=error', HERE / 'i3-vsync.patch'], cwd=tmp, check=True)
    checked('sparseHistory' in source.read_text(), 'missing Display I3 Activity overlay')
    return source


def expose_state(obj, commands):
    """Promote three local records in this module only. Preserve all relocation targets."""
    data = bytearray(obj.read_bytes())
    cmds = dict(commands(data))
    sym, dys, seg = cmds[2], cmds[11], cmds[0x19]
    offset, count, strings, size = struct.unpack_from('<4I', data, sym + 8)
    first, locals_, ext, public, undef, imports, *other = struct.unpack_from('<18I', data, dys + 8)
    checked(first == 0 and locals_ == ext and ext + public == undef and undef + imports == count
            and not any(other), 'unexpected DpuFlip dynamic symbol table')
    names = data[strings:strings + size]
    records = [data[i:i+16] for i in range(offset, strings, 16)]
    selected = []
    for i, record in enumerate(records[:locals_]):
        start = struct.unpack_from('<I', record)[0]
        if names[start:names.index(0, start)].decode() in STATE:
            checked(record[4] == 0x0e, 'expected local N_SECT')
            record[4] |= 1  # N_EXT
            selected.append(i)
    checked(len(selected) == len(STATE), 'missing DpuFlip state')
    # Keep LC_DYSYMTAB groups contiguous. No symbol is dropped or duplicated.
    order = [i for i in range(locals_) if i not in selected] + selected + list(range(ext, count))
    new = {old: i for i, old in enumerate(order)}
    data[offset:strings] = b''.join(records[i] for i in order)
    struct.pack_into('<3I', data, dys + 12, locals_ - len(STATE), ext - len(STATE), public + len(STATE))
    for index in range(struct.unpack_from('<I', data, seg + 64)[0]):
        reloc, n = struct.unpack_from('<II', data, seg + 72 + 80 * index + 56)
        for pos in range(reloc + 4, reloc + 8 * n, 8):
            info = struct.unpack_from('<I', data, pos)[0]
            if info & (1 << 27):  # r_extern. Leave section numbers and ADDENDs alone.
                struct.pack_into('<I', data, pos, (info & 0xff000000) | new[info & 0xffffff])
    obj.write_bytes(data)


def relocs(obj):
    return [line.split() for line in output('llvm-objdump', '-r', obj).splitlines()
            if 'ARM64_RELOC_' in line]


def undefined(obj):
    return set(output('llvm-nm', '-u', obj).split())


def apply(w, k):
    w, k = Path(w).resolve(), Path(k).resolve()
    d = k / 'Sm8750Dpu'
    checked(k == w / 'native-kexts' and d.resolve() == d and w != (ROOT.parent / 'work').resolve(),
            'use an isolated F1.1 staging directory')
    manifest = d / 'objects.json'
    entries = json.loads(manifest.read_text())
    prefix = '/build/native-kexts/Sm8750Dpu/'
    for name in ('Sm8750Dpu.o', 'DpuFlip.o', 'Y700Board.o', 'Y700RefreshDpu.o'):
        checked(entries.count(prefix + name) == 1 and (d / name).is_file(), 'missing ' + name)
    checked(['0000000000000b48', 'ARM64_RELOC_BRANCH26', '_y700_dpu_vsync_or_refresh']
            in relocs(d / 'Sm8750Dpu.o'), 'missing E refresh dispatch')
    extra = 'Y700IdleCounts.o'
    checked(prefix + extra not in entries and not (d / extra).exists(), 'duplicate I3 overlay')
    checked(hashlib.sha256((d / 'DpuFlip.o').read_bytes()).hexdigest() == FLIP_SHA,
            'unexpected DpuFlip.o (private layout and hook must match)')
    av = runpy.run_path(str(ROOT / 'y700_av/build.py'))
    additions = runpy.run_path(str(ROOT / 'y700_peripherals/additions.py'))
    with tempfile.TemporaryDirectory(dir=w, prefix='i3-') as t:
        tmp = Path(t)
        refresh, counts, flip = tmp / 'Y700RefreshDpu.o', tmp / extra, tmp / 'DpuFlip.o'
        av['cc'](derive(tmp), refresh, ('-I', HERE, '-mgeneral-regs-only', '-fno-builtin'))
        checked(undefined(refresh) == undefined(d / refresh.name), 'unexpected refresh dependencies')
        checked(not re.search(r'\s(?:blr|br)\s+x\d+', output('llvm-objdump', '-d', refresh)),
                'indirect call in refresh overlay')
        additions['sdk'](HERE / 'idle_counts.cpp', counts)
        # Match the original sysctl_oid parent, handler and SYSCTL_OUT signatures.
        asm = output('llvm-objdump', '-d', counts)
        checked(additions['check_calls'](counts) == {'26663'} and
                re.search(r'movk\s+x\d+, #56137, lsl #48\s+\w+: \w+\s+pacda', asm) and
                re.search(r'mov\s+x17, #3630\s+\w+: \w+\s+pacia', asm),
                'sysctl kernel PAC mismatch')
        shutil.copyfile(d / flip.name, flip)
        checked(undefined(counts) - undefined(flip) == STATE, 'unexpected counts dependencies')
        expected = relocs(flip)
        hook = ['0000000000002d7c', 'ARM64_RELOC_BRANCH26', '_sysctl_register_oid']
        expected[expected.index(hook)][2] = '_y700_register_idle_counts'
        av['patch'](flip, FLIP_SHA, {}, {0x2d7c: 'y700_register_idle_counts'})
        expose_state(flip, av['commands'])
        checked(relocs(flip) == expected, 'unexpected DpuFlip relocation change')
        checked(STATE <= set(output('llvm-nm', '-g', flip).split()), 'missing DpuFlip symbols')
        staged = tmp / manifest.name
        staged.write_text(json.dumps(entries + [prefix + extra]))
        for obj in (flip, counts, refresh, staged):
            obj.replace(d / obj.name)
    print('PASS F1.1 Display I3 Activity calibration, sparse keepalive and machdep.sm8750_dpu_idle_counts')
