#!/usr/bin/env python3
# SPDX-License-Identifier: BSD-2-Clause-Patent
"""Build the TB322FU 60/90/120/165 Hz refresh overlay."""
import hashlib, json, struct, subprocess as sp, sys
from pathlib import Path

here = Path(__file__).resolve().parent
root = here.parent
sys.path.insert(0, str(root / "y700_status"))
import firmware
from firmware import av, display

GOP_SHA = '539d1f53b02c3c6b4ed921cc67b1c8f2d0c6a9a5f2bf478ea10cd5764e70bdc4'
DPU_SHA = 'd35eab522254eab58ebbae4dfae0c4ca8df4168e32aa5f55a34d5946311f7599'


def verify_no_indirect_calls(obj: Path) -> None:
    """Host clang emits unsigned blr/br for C++ virtual calls; ensure our freestanding
    overlay objects use only direct symbol calls (100% arm64e PAC-safe)."""
    asm = sp.check_output(['llvm-objdump', '-d', str(obj)], text=True)
    bad = [l.strip() for l in asm.splitlines() if '\tblr\t' in l or '\tbr\t' in l]
    assert not bad, f'unexpected indirect call in {obj}: {bad[:5]}'


def patch_gop(path: Path) -> None:
    """Patch NativeGopDisplay.o with 3 hooks:
      1. createDisplayAttributes (0x3d48..0x3d5c) -> bl _y700_setup_timings
      2. get_timing_attributes_gated (0x135e4)    -> b  _y700_get_timing_attributes_gated
      3. set_digital_out_mode (0x136a0)           -> b  _y700_set_digital_out_mode
    """
    b = bytearray(path.read_bytes())
    assert hashlib.sha256(b).hexdigest() == GOP_SHA, (path, hashlib.sha256(b).hexdigest())
    cmds = dict(av.commands(b))
    sec = cmds[0x19] + 72
    assert b[sec:sec + 7] == b'__text\0'
    text = struct.unpack_from('<I', b, sec + 48)[0]
    reloc_off, reloc_cnt = struct.unpack_from('<II', b, sec + 56)

    def rd(pc: int) -> int:
        return struct.unpack_from('<I', b, text + pc)[0]

    def wr(pc: int, word: int) -> None:
        struct.pack_into('<I', b, text + pc, word)

    # Verify original instructions before patching.
    expected = {
        0x3d48: 0x52807d08,  # mov w8, #0x3e8
        0x3d4c: 0xf9000808,  # str x8, [x0, #0x10]
        0x3d50: 0xb9001808,  # str w8, [x0, #0x18]
        0x3d54: 0xaa0003fb,  # mov x27, x0
        0x3d58: 0xaa1403e1,  # mov x1, x20
        0x3d5c: 0x94000000,  # bl ioavTimingSetColorElements
        0x135e4: 0xb40005a1, # cbz x1, 0x13698
        0x1363c: 0x94000000, # bl _nanoseconds_to_absolutetime
        0x136a0: 0xd503237f, # pacibsp
        0x137e8: 0x94000000, # bl NativeGopDisplay::dpuService
    }
    for pc, insn in expected.items():
        assert rd(pc) == insn, f'{hex(pc)}: got {hex(rd(pc))}, want {hex(insn)}'

    # Hook 1: pass (timing120=x0, timingColors=x20->x1, timings=x22->x2, self=x19->x3) and preserve x27=x0.
    wr(0x3d48, 0xaa0003fb)  # mov x27, x0
    wr(0x3d4c, 0xaa1403e1)  # mov x1, x20
    wr(0x3d50, 0xaa1603e2)  # mov x2, x22
    wr(0x3d54, 0xaa1303e3)  # mov x3, x19
    wr(0x3d58, 0xd503201f)  # nop
    wr(0x3d5c, 0x94000000)  # bl _y700_setup_timings

    # Hook 2: tail-branch get_timing_attributes_gated -> _y700_get_timing_attributes_gated (reusing 0x1363c reloc).
    wr(0x135e4, 0x14000000) # b _y700_get_timing_attributes_gated
    wr(0x1363c, 0xd503201f) # nop (dead tail)

    # Hook 3: tail-branch set_digital_out_mode -> _y700_set_digital_out_mode (reusing 0x137e8 reloc).
    wr(0x136a0, 0x14000000) # b _y700_set_digital_out_mode
    wr(0x137e8, 0xd503201f) # nop (dead tail)

    # Update Mach-O symtab, dysymtab, and __text relocations (0 file layout shift!).
    sym = cmds[2]
    dys = cmds[11]
    sy, n, st, sz = struct.unpack_from('<4I', b, sym + 8)
    assert sy + 16 * n == st and len(b) == st + sz
    rel = list(struct.iter_unpack('<II', b[reloc_off:reloc_off + reloc_cnt * 8]))

    retargets = [
        (0x3d5c, 0x3d5c, 'y700_setup_timings'),
        (0x1363c, 0x135e4, 'y700_get_timing_attributes_gated'),
        (0x137e8, 0x136a0, 'y700_set_digital_out_mode'),
    ]
    for old_pc, new_pc, name in retargets:
        idx = [i for i, (addr, info) in enumerate(rel) if addr == old_pc and (info >> 24) == 0x2d]
        assert len(idx) == 1, (hex(old_pc), idx)
        rel[idx[0]] = (new_pc, 0x2d000000 | n)
        b[st:st] = struct.pack('<IBBHQ', sz, 1, 0, 0, 0)
        label = b'_' + name.encode() + b'\0'
        b.extend(label)
        sz += len(label)
        st += 16
        n += 1

    b.extend(bytes(-len(b) % 8))
    struct.pack_into('<III', b, sym + 12, n, st, len(b) - st)
    undef_cnt = struct.unpack_from('<I', b, dys + 28)[0]
    struct.pack_into('<I', b, dys + 28, undef_cnt + len(retargets))

    # Mach-O __text relocations are sorted by descending r_address.
    rel.sort(key=lambda e: -e[0])
    for i, pair in enumerate(rel):
        struct.pack_into('<II', b, reloc_off + 8 * i, *pair)

    path.write_bytes(b)

    # Audit relocations and patched disassembly.
    rel_out = sp.check_output(['llvm-objdump', '-r', str(path)], text=True)
    for _, new_pc, name in retargets:
        assert any(l.split() == [f'{new_pc:016x}', 'ARM64_RELOC_BRANCH26', '_' + name]
                   for l in rel_out.splitlines()), name


def patch_dpu(path: Path) -> None:
    """Redirect Sm8750Dpu::callPlatformFunction's call to vsyncFunction (0xb48)
    to _y700_dpu_vsync_or_refresh."""
    av.patch(path, DPU_SHA, {}, {0xb48: 'y700_dpu_vsync_or_refresh'})
    rel_out = sp.check_output(['llvm-objdump', '-r', str(path)], text=True)
    assert any(l.split() == ['0000000000000b48', 'ARM64_RELOC_BRANCH26', '_y700_dpu_vsync_or_refresh']
               for l in rel_out.splitlines())


def apply_refresh_overlay() -> None:
    # 1. Sm8750Dpu refresh switcher
    dpu_dir = display.k / 'Sm8750Dpu'
    dpu_obj = dpu_dir / 'Y700RefreshDpu.o'
    av.cc(here / 'dpu_refresh.cpp', dpu_obj, ('-I', here, '-mgeneral-regs-only', '-fno-builtin'))
    verify_no_indirect_calls(dpu_obj)
    patch_dpu(dpu_dir / 'Sm8750Dpu.o')
    dpu_manifest = dpu_dir / 'objects.json'
    dpu_objs = json.loads(dpu_manifest.read_text())
    assert not any('Y700RefreshDpu' in x for x in dpu_objs)
    dpu_manifest.write_text(json.dumps(dpu_objs + ['/build/native-kexts/Sm8750Dpu/Y700RefreshDpu.o']))

    # 2. NativeGopDisplay multi-refresh modes
    gop_dir = display.k / 'NativeGopDisplay'
    gop_obj = gop_dir / 'Y700RefreshGop.o'
    av.cc(here / 'gop_refresh.cpp', gop_obj, ('-I', here, '-mgeneral-regs-only', '-fno-builtin'))
    verify_no_indirect_calls(gop_obj)
    patch_gop(gop_dir / 'NativeGopDisplay.o')
    gop_manifest = gop_dir / 'objects.json'
    gop_objs = json.loads(gop_manifest.read_text())
    assert not any('Y700RefreshGop' in x for x in gop_objs)
    gop_manifest.write_text(json.dumps(gop_objs + ['/build/native-kexts/NativeGopDisplay/Y700RefreshGop.o']))
    print('PASS Y700RefreshDpu.o & Y700RefreshGop.o compiled, PAC-audited, and hooked')


TAGS = (b'Y700Refresh:', b'Y700RefreshDPU:', b'Sm8750DpuSetRefreshHz')

if __name__ == '__main__':
    firmware.build_board(here, apply_refresh_overlay, tags=TAGS)
