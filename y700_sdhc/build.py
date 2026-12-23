#!/usr/bin/env python3
# SPDX-License-Identifier: BSD-2-Clause-Patent
"""Build TB322FU storage, sleep, audio, torch and sensor overlays."""
import hashlib, importlib.util, json, struct, subprocess as sp, sys
from pathlib import Path

here = Path(__file__).resolve().parent
root = here.parent
sys.path.insert(0, str(root / "y700_status"))
import firmware
from firmware import av, display

_ref_spec = importlib.util.spec_from_file_location('y700_refresh_build', root / 'y700_refresh/build.py')
refresh_build = importlib.util.module_from_spec(_ref_spec)
_ref_spec.loader.exec_module(refresh_build)

RAMBLOCK_SHA = '66876902f56135f0b3391fbcf9393246e15627bcf824ea6fc7c6e8107107afe0'
KEYSTORE_SHA = '48b0201aab8cc26e6e3d1d716a19a7dfcd40a96ffce5f7818c16e70e8408042f'
TORCH_SHA = '6022011488345aa8eddf4dfc56e30c3749952eb9bba7d36b284b09c592e46c63'


def verify_no_indirect_calls(obj: Path, require_pac_thread: bool = True) -> None:
    """Ensure freestanding arm64e overlay uses zero unsigned blr/br indirect calls,
    and optionally verify arm64e PAC signing (pacia x16, x17 with 0xd507) for kernel_thread_start."""
    asm = sp.check_output(['llvm-objdump', '-d', str(obj)], text=True)
    bad = [l.strip() for l in asm.splitlines() if '\tblr\t' in l or '\tbr\t' in l]
    assert not bad, f'unexpected indirect call in {obj}: {bad[:5]}'
    if require_pac_thread:
        assert 'pacia\tx16, x17' in asm and '#0xd507' in asm, 'missing PAC pacia 0xd507 on kernel_thread_start'


def patch_ramblock(path: Path) -> None:
    """Patch NativeRamBlock.o to spawn Y700Sdhc and dispatch gSd.disk on NativeProjectDisk.

    Hooks:
      1. publishWhenBSDMatched (0x2430): bl NativeRamBlock::joinPower -> bl _y700_sd_after_join_power
      2. NativeProjectDisk vtable targets (tail-branch b _y700_sd_*):
         - 0x5c4c doEjectMedia
         - 0x5c6c doSynchronizeCache
         - 0x5c74 getVendorString              (replaces PAGE21/PAGEOFF12 relocs)
         - 0x5c80 getProductString             (replaces PAGE21/PAGEOFF12 relocs)
         - 0x5c98 getAdditionalDeviceInfoString (replaces PAGE21/PAGEOFF12 relocs)
         - 0x5cb4 reportEjectability
         - 0x5cc0 reportMaxValidBlock
         - 0x5cd8 reportMediaState
         - 0x5cf0 reportRemovability
         - 0x5cfc reportWriteProtection
      3. NativeProjectDisk::doAsyncReadWrite (0x5d64..0x5d7c):
         If [this + 0x98] (sizeBytes) != 0 -> branch to 0x5d80 (original disk0 path untouched!)
         Else -> bl _y700_sd_doAsyncReadWrite; mov w19, w0; b 0x5eb8 (normal epilogue + retab!)
    """
    b = bytearray(path.read_bytes())
    assert hashlib.sha256(b).hexdigest() == RAMBLOCK_SHA, (path, hashlib.sha256(b).hexdigest())

    # Parse Mach-O 64-bit load commands & sections
    ncmds = struct.unpack_from('<I', b, 16)[0]
    off = 32
    seg_off = sym_off = dys_off = None
    linkedit_cmds = []  # (cmd, off) for LC_DATA_IN_CODE (0x29), LC_LINKER_OPTIMIZATION_HINT (0x2e), etc.
    for _ in range(ncmds):
        cmd, cmdsize = struct.unpack_from('<II', b, off)
        if cmd == 0x19:
            seg_off = off
        elif cmd == 0x2:
            sym_off = off
        elif cmd == 0xb:
            dys_off = off
        elif cmd in (0x26, 0x29, 0x2e):
            linkedit_cmds.append((cmd, off))
        off += cmdsize
    assert seg_off is not None and sym_off is not None and dys_off is not None

    nsects = struct.unpack_from('<I', b, seg_off + 64)[0]
    text_sec_off = seg_off + 72
    assert b[text_sec_off:text_sec_off + 7] == b'__text\0'
    text_foff = struct.unpack_from('<I', b, text_sec_off + 48)[0]
    text_reloff, text_nreloc = struct.unpack_from('<II', b, text_sec_off + 56)

    def rd(pc: int) -> int:
        return struct.unpack_from('<I', b, text_foff + pc)[0]

    def wr(pc: int, word: int) -> None:
        struct.pack_into('<I', b, text_foff + pc, word)

    # Verify exact original instructions at every patch site!
    expected = {
        0x2430: 0x94000000,  # bl NativeRamBlock::joinPower
        0x49c0: 0x94000000,  # setPowerState (kOn): bl _lck_mtx_unlock
        0x4a58: 0x94000000,  # setPowerState (kOff): bl _lck_mtx_unlock
        0x5c4c: 0x528058e0,  # doEjectMedia: mov w0, #0x2c7
        0x5c6c: 0x52800000,  # doSynchronizeCache: mov w0, #0
        0x5c74: 0x90000000,  # getVendorString: adrp x0, ...
        0x5c78: 0x91000000,  # getVendorString: add x0, x0, #0
        0x5c80: 0x90000000,  # getProductString: adrp x0, ...
        0x5c84: 0x91000000,  # getProductString: add x0, x0, #0
        0x5c98: 0x90000000,  # getAdditionalDeviceInfoString: adrp x0, ...
        0x5c9c: 0x91000000,  # getAdditionalDeviceInfoString: add x0, x0, #0
        0x5cb4: 0x3900003f,  # reportEjectability: strb wzr, [x1]
        0x5cc0: 0xf9404c08,  # reportMaxValidBlock: ldr x8, [x0, #0x98]
        0x5cd8: 0x52800028,  # reportMediaState: mov w8, #1
        0x5cf0: 0x3900003f,  # reportRemovability: strb wzr, [x1]
        0x5cfc: 0x52800028,  # reportWriteProtection: mov w8, #1
        0x5d64: 0xaa0003f6,  # doAsyncReadWrite: mov x22, x0
        0x5d68: 0xf9404c08,  # ldr x8, [x0, #0x98]
        0x5d6c: 0xd349fd08,  # lsr x8, x8, #9
        0x5d70: 0xcb020109,  # sub x9, x8, x2
        0x5d74: 0xeb02011f,  # cmp x8, x2
        0x5d78: 0xfa498062,  # ccmp x3, x9, #2, hi
        0x5d7c: 0x540009e8,  # b.hi 0x5eb8
    }
    for pc, insn in expected.items():
        assert rd(pc) == insn, f'{hex(pc)}: got {hex(rd(pc))}, want {hex(insn)}'

    # Patch instructions:
    # 1. publishWhenBSDMatched (0x2430): keep bl 0x0 (reloc retargeted below)
    wr(0x2430, 0x94000000)

    # 2. NativeProjectDisk tiny methods -> tail branch `b _y700_sd_*`
    tail_hooks = [
        (0x5c4c, 'y700_sd_doEjectMedia'),
        (0x5c6c, 'y700_sd_doSynchronizeCache'),
        (0x5c74, 'y700_sd_getVendorString'),
        (0x5c80, 'y700_sd_getProductString'),
        (0x5c98, 'y700_sd_getAdditionalDeviceInfoString'),
        (0x5cb4, 'y700_sd_reportEjectability'),
        (0x5cc0, 'y700_sd_reportMaxValidBlock'),
        (0x5cd8, 'y700_sd_reportMediaState'),
        (0x5cf0, 'y700_sd_reportRemovability'),
        (0x5cfc, 'y700_sd_reportWriteProtection'),
    ]
    for pc, _ in tail_hooks:
        wr(pc, 0x14000000)  # b 0 (relocated)
    # Clean dead adrp/add tails on the 3 string getters
    for pc in (0x5c78, 0x5c84, 0x5c9c):
        wr(pc, 0xd503201f)  # nop

    # 3. NativeProjectDisk::doAsyncReadWrite (0x5d64..0x5d7c):
    #   5d64: mov  x22, x0            (0xaa0003f6)
    #   5d68: ldr  x8, [x0, #0x98]    (0xf9404c08)
    #   5d6c: cbnz x8, +0x14 (->5d80) (0xb50000a8)
    #   5d70: bl   _y700_sd_doAsyncReadWrite (0x94000000)
    #   5d74: mov  w19, w0            (0x2a0003f3)
    #   5d78: b    +0x140 (->0x5eb8)  (0x14000050)
    #   5d7c: nop                     (0xd503201f)
    wr(0x5d64, 0xaa0003f6)
    wr(0x5d68, 0xf9404c08)
    wr(0x5d6c, 0xb50000a8)  # cbnz x8, #0x14 (0x5d6c + 0x14 = 0x5d80)
    wr(0x5d70, 0x94000000)  # bl _y700_sd_doAsyncReadWrite
    wr(0x5d74, 0x2a0003f3)  # mov w19, w0
    wr(0x5d78, 0x14000050)  # b #0x140 (0x5d78 + 0x140 = 0x5eb8)
    wr(0x5d7c, 0xd503201f)  # nop

    # Update relocations, symtab, and dysymtab!
    sy, nsyms, st, strsize = struct.unpack_from('<4I', b, sym_off + 8)
    assert sy + 16 * nsyms == st and len(b) == st + strsize

    # Read existing __text relocations and remove dead PAGE21/PAGEOFF12 relocs + old 0x2430/0x49c0/0x4a58 relocs
    text_rels = list(struct.iter_unpack('<II', b[text_reloff:text_reloff + text_nreloc * 8]))
    drop_pcs = {0x2430, 0x49c0, 0x4a58, 0x5c74, 0x5c78, 0x5c80, 0x5c84, 0x5c98, 0x5c9c}
    dropped = [r for r in text_rels if r[0] in drop_pcs]
    assert len(dropped) == 9, f'expected 9 dropped relocs, got {len(dropped)}'
    text_rels = [r for r in text_rels if r[0] not in drop_pcs]

    # Add new undefined symbols for all 14 hooks
    new_hooks = [
        (0x2430, 'y700_sd_after_join_power'),
        (0x49c0, 'y700_sd_unlock_after_on'),
        (0x4a58, 'y700_sd_unlock_after_off'),
        (0x5d70, 'y700_sd_doAsyncReadWrite'),
    ] + tail_hooks

    new_sym_entries = bytearray()
    new_str_bytes = bytearray()
    cur_str_off = strsize
    cur_nsyms = nsyms
    for pc, name in new_hooks:
        # ARM64_RELOC_BRANCH26 = 2, r_pcrel=1, r_length=2, r_extern=1 => 0x2d000000 | sym_idx
        text_rels.append((pc, 0x2d000000 | cur_nsyms))
        new_sym_entries.extend(struct.pack('<IBBHQ', cur_str_off, 1, 0, 0, 0))
        label = b'_' + name.encode() + b'\0'
        new_str_bytes.extend(label)
        cur_str_off += len(label)
        cur_nsyms += 1

    # Mach-O __text relocations are sorted by descending r_address
    text_rels.sort(key=lambda e: -e[0])
    new_nreloc = len(text_rels)
    delta_reloc = new_nreloc - text_nreloc
    delta_bytes = delta_reloc * 8
    assert delta_bytes == 5 * 8  # +12 added - 7 dropped = +5 relocs = +40 bytes

    # Splice new __text relocation table in place and shift all subsequent file offsets by delta_bytes!
    old_rel_end = text_reloff + text_nreloc * 8
    new_rel_blob = b''.join(struct.pack('<II', a, info) for a, info in text_rels)

    # First insert symbols & strings BEFORE shifting (using original sy/st offsets), then splice relocs.
    b[st:st] = new_sym_entries
    b.extend(new_str_bytes)
    b.extend(bytes(-len(b) % 8))
    new_st = st + len(new_sym_entries)
    new_strsize = len(b) - new_st

    # Now splice __text reloc table (shifts everything at >= old_rel_end by delta_bytes)
    b[text_reloff:old_rel_end] = new_rel_blob

    # Update __text nreloc
    struct.pack_into('<I', b, text_sec_off + 60, new_nreloc)

    # Shift reloff of every OTHER section whose reloff >= old_rel_end
    for i in range(1, nsects):
        s_off = seg_off + 72 + i * 80
        s_reloff, s_nreloc = struct.unpack_from('<II', b, s_off + 56)
        if s_nreloc > 0 and s_reloff >= old_rel_end:
            struct.pack_into('<I', b, s_off + 56, s_reloff + delta_bytes)

    # Shift linkedit_data_command offsets (and disable LC_LINKER_OPTIMIZATION_HINT since we patched adrp+add -> b+nop)
    for lcmd, loff in linkedit_cmds:
        doff, dsz = struct.unpack_from('<II', b, loff + 8)
        if doff >= old_rel_end:
            doff += delta_bytes
        if lcmd == 0x2e:
            dsz = 0
        struct.pack_into('<II', b, loff + 8, doff, dsz)

    # Shift LC_SYMTAB (symoff, stroff) and update nsyms, strsize
    struct.pack_into('<4I', b, sym_off + 8, sy + delta_bytes, cur_nsyms, new_st + delta_bytes, new_strsize)

    # Update LC_DYSYMTAB nundefsym
    undef_cnt = struct.unpack_from('<I', b, dys_off + 28)[0]
    struct.pack_into('<I', b, dys_off + 28, undef_cnt + len(new_hooks))

    path.write_bytes(b)

    # Audit every single relocation and verify llvm-objdump parses the patched object cleanly!
    rel_out = sp.check_output(['llvm-objdump', '-r', str(path)], text=True)
    for pc, name in new_hooks:
        assert any(l.split() == [f'{pc:016x}', 'ARM64_RELOC_BRANCH26', '_' + name]
                   for l in rel_out.splitlines()), f'missing reloc {hex(pc)} {name}'
    # Also verify doAsyncReadWrite branch targets disassemble to exact addresses 0x5d80 and 0x5eb8!
    dis = sp.check_output(
        ['llvm-objdump', '-d', '--start-address=0x5d64', '--stop-address=0x5d84', str(path)],
        text=True,
    )
    assert '0x5d80' in dis and '0x5eb8' in dis, dis


def apply_sleep_overlay() -> None:
    """Shorten pure kext-only bootArg keys (none in kernel, none in userland, none platform functions)
    so Y700 s2idle deep-sleep flags fit in the exact 74,892-byte ADT & 167,441,696-byte BOOT.BIN,
    and permanently disable OnePlus XN242 coldInit() in DpuSlices.o."""
    # Disable DpuCold (OnePlus ldob12 / XN242 panel GPIOs) in DpuSlices.o: 0x680 cbz w8, 0x7ec -> b 0x7ec
    slices = display.d / 'DpuSlices.o'
    sb = bytearray(slices.read_bytes())
    ncmds = struct.unpack_from('<I', sb, 16)[0]
    off = 32
    text_foff = None
    for _ in range(ncmds):
        cmd, cmdsize = struct.unpack_from('<II', sb, off)
        if cmd == 0x19:
            assert sb[off + 72:off + 79] == b'__text\0'
            text_foff = struct.unpack_from('<I', sb, off + 72 + 48)[0]
            break
        off += cmdsize
    assert text_foff is not None
    cur = struct.unpack_from('<I', sb, text_foff + 0x680)[0]
    assert cur == 0x34000b68, f'unexpected DpuSlices.o @0x680: {hex(cur)}'
    struct.pack_into('<I', sb, text_foff + 0x680, 0x1400005b)  # b 0x7ec (skip coldInit)
    slices.write_bytes(sb)

    renames = [
        ('sm8750-gpu-mem-ws-reserve-mib', 'ygw', [display.k / 'Sm8750Gpu/Sm8750Gpu.o', display.k / 'Sm8750Gpu/coalesced/Sm8750Gpu.o']),
        ('sm8750-gpu-idle-ddr', 'ygd', [display.k / 'Sm8750Gpu/Sm8750Gpu.o', display.k / 'Sm8750Gpu/coalesced/Sm8750Gpu.o']),
        ('sm8750-gpu-user-vm', 'ygu', [display.k / 'Sm8750Gpu/Sm8750Gpu.o', display.k / 'Sm8750Gpu/coalesced/Sm8750Gpu.o']),
        ('sm8750-usbhost-handoff', 'yhh', [display.k / 'Sm8750UsbHost/Sm8750UsbHost.o', display.k / 'Sm8750Dwc3/Sm8750Dwc3.o']),
        ('sm8750-usb-net-txflow', 'ynt', [display.k / 'Sm8750Dwc3/Sm8750Dwc3.o']),
        ('sm8750-usb-trace', 'yut', [display.k / 'Sm8750Dwc3/Sm8750Dwc3.o']),
        ('sm8750-usbhost-a2', 'yha', [display.k / 'Sm8750UsbHost/Sm8750UsbHost.o']),
        ('sm8750-video-vt', 'yvv', [display.k / 'Sm8750Video/Sm8750Video.o', display.k / 'Sm8750Video/Sm8750VideoVTParavirt.o']),
        ('sm8750-wifi-apple80211', 'ywa', [display.k / 'Sm8750Wifi/Sm8750Wifi.o', display.k / 'Sm8750WifiEthernet/Sm8750WifiEthernet.o']),
        ('sm8750-wifi-native-boot', 'ywn', [display.k / 'Sm8750Wifi/Sm8750Wifi.o']),
        ('sm8750-wifi-l8status', 'ywl', [display.k / 'Sm8750Wifi/Sm8750Wifi.o']),
        ('sm8750-usb-handoff', 'yuh', [display.k / 'Sm8750Dwc3/Sm8750Dwc3.o', display.k / 'Sm8750UsbHost/Sm8750UsbHost.o']),
    ]
    for old, new, objs in renames:
        for obj in objs:
            display.rename(obj, old, new)
    print('PASS Y700 s2idle deep-sleep + torch/sensors boot-arg aliases + DpuCold disable applied')


def apply_mic_overlay() -> None:
    """Enable Y700 Gen 4 built-in dual-AMIC microphone capture on WCD939x SoundWire.

    TB322FU live.dts + mixer_paths_sun_qrd_sku2.xml + resourcemanager_sun_qrd_sku2.xml:
      - Same SM8750 LPASS macros, LPI SWR GPIOs (0/1/2/14 & 3/4/5), WCD reset GPIO 101,
        WCD939x SoundWire TX/RX slaves (0x0217:0x010e UID 3/4), CODEC_DMA-LPAIF_RXTX-TX-3.
      - Paths: AMIC1/ADC1/MICBIAS1/DEC0 + AMIC4/ADC2/MICBIAS4/DEC1 (was AMIC5/ADC4/MICBIAS3/DEC1).
      - MICBIAS1 & MICBIAS4 = 2000 mV (code 0x14, was 2700 mV code 0x22); ADC gain = 12 (was 13).
      - SoundWire DP1 channel mask = 0x3 (ADC1+ADC2, was 0x9 for ADC1+ADC4).
    """
    aud = display.k / 'ErhaiAudio'

    def macho_section_offset(buf: bytes, secname: bytes) -> tuple[int, int]:
        ncmds = struct.unpack_from('<I', buf, 16)[0]
        off = 32
        for _ in range(ncmds):
            cmd, cmdsize = struct.unpack_from('<II', buf, off)
            if cmd == 0x19:
                nsects = struct.unpack_from('<I', buf, off + 64)[0]
                for i in range(nsects):
                    s = off + 72 + i * 80
                    if buf[s:s + 16].split(b'\0', 1)[0] == secname:
                        addr = struct.unpack_from('<Q', buf, s + 32)[0]
                        foff = struct.unpack_from('<I', buf, s + 48)[0]
                        return addr, foff
            off += cmdsize
        raise ValueError(f'missing section {secname!r}')

    # 1. ErhaiAudio.o: restore capture usability check at 0x2724 (undo y700_av disable)
    ea = aud / 'ErhaiAudio.o'
    b = bytearray(ea.read_bytes())
    _, tfoff = macho_section_offset(b, b'__text')
    assert struct.unpack_from('<I', b, tfoff + 0x2724)[0] == 0x52800013
    struct.pack_into('<I', b, tfoff + 0x2724, 0xaa0003f3)
    ea.write_bytes(b)

    # 2. CaptureHardware.o: paths[1] {5,4,3,1} -> {4,2,4,1} and status string
    ch = aud / 'CaptureHardware.o'
    b = bytearray(ch.read_bytes())
    caddr, cfoff = macho_section_offset(b, b'__const')
    p1 = cfoff + (0x31f0 - caddr)
    assert struct.unpack_from('<4I', b, p1) == (5, 4, 3, 1), struct.unpack_from('<4I', b, p1)
    struct.pack_into('<4I', b, p1, 4, 2, 4, 1)
    old_s, new_s = b'ADC1/ADC4 and DEC0/DEC1 active\0', b'ADC1/ADC2 and DEC0/DEC1 active\0'
    assert b.count(old_s) == 1
    b = bytearray(bytes(b).replace(old_s, new_s))
    ch.write_bytes(b)

    # 3. SoundWire.o: DP1 active ADC mask 0x9 (ADC1+ADC4) -> 0x3 (ADC1+ADC2)
    sw = aud / 'SoundWire.o'
    b = bytearray(sw.read_bytes())
    _, tfoff = macho_section_offset(b, b'__text')
    assert struct.unpack_from('<I', b, tfoff + 0xc80)[0] == 0x52800122
    struct.pack_into('<I', b, tfoff + 0xc80, 0x52800062)
    sw.write_bytes(b)

    # 4. Wcd9390.o: paths[1] {5,4,3,1} -> {4,2,4,1}, micbias 2700 mV (0x22) -> 2000 mV (0x14), ADC gain 13 -> 12
    wc = aud / 'Wcd9390.o'
    b = bytearray(wc.read_bytes())
    _, tfoff = macho_section_offset(b, b'__text')
    caddr, cfoff = macho_section_offset(b, b'__const')
    p1 = cfoff + (0x5a8 - caddr)
    assert struct.unpack_from('<4I', b, p1) == (5, 4, 3, 1), struct.unpack_from('<4I', b, p1)
    struct.pack_into('<4I', b, p1, 4, 2, 4, 1)
    wcd_words = {
        0xb4: (0x52800443, 0x52800283),   # micbias1: 0x22 -> 0x14 (2000 mV)
        0xe4: (0x52800443, 0x52800283),   # micbias2: 0x22 -> 0x14 (2000 mV)
        0x114: (0x52800443, 0x52800283),  # micbias3: 0x22 -> 0x14 (2000 mV)
        0x144: (0x52800443, 0x52800283),  # micbias4: 0x22 -> 0x14 (2000 mV)
        0x3bc: (0x528001a3, 0x52800183),  # adc_gain: 13 -> 12
        0x404: (0x52800c43, 0x52800a83),  # verify biasControl: 0x40|0x22 -> 0x40|0x14
    }
    for pc, (old_w, new_w) in wcd_words.items():
        cur = struct.unpack_from('<I', b, tfoff + pc)[0]
        assert cur == old_w, f'Wcd9390.o {hex(pc)}: got {hex(cur)}, want {hex(old_w)}'
        struct.pack_into('<I', b, tfoff + pc, new_w)
    wc.write_bytes(b)
    print('PASS Y700 built-in dual-AMIC microphone overlay applied (AMIC1/ADC1/MB1 + AMIC4/ADC2/MB4 @ 2000mV)')


def sleep_boot_args(s: str) -> str:
    # Enable SM8750 s2idle deep sleep (state=2 cl5, power-key wake only, Hall/lid disabled for Y700,
    # DPU scanout stop with DpuCold permanently disabled, GPU/UFS/SDHC/Wi-Fi full power-down),
    # plus rear flash torch (sm8750-torch=2), ADSP sensors suite (sm8750-sensors=4), and auto-rotation (sm8750-rotate=3).
    # Omit redundant sm8750-usb-smmu=2 (already defaults to 2 when handoff=1 & usbhost-handoff=6).
    s = display.change(s, 'ys=0', 'ys=1')
    s = display.change(s, ' sm8750-usb-smmu=2', '')
    for old, new in [
        ('sm8750-gpu-mem-ws-reserve-mib=', 'ygw='),
        ('sm8750-gpu-idle-ddr=', 'ygd='),
        ('sm8750-gpu-user-vm=', 'ygu='),
        ('sm8750-usbhost-handoff=', 'yhh='),
        ('sm8750-usb-net-txflow=', 'ynt='),
        ('sm8750-usb-trace=', 'yut='),
        ('sm8750-usbhost-a2=', 'yha='),
        ('sm8750-video-vt=', 'yvv='),
        ('sm8750-wifi-apple80211=', 'ywa='),
        ('sm8750-wifi-native-boot=', 'ywn='),
        ('sm8750-wifi-l8status=', 'ywl='),
        ('sm8750-usb-handoff=', 'yuh='),
    ]:
        s = display.change(s, old, new)
    return (
        s + ' sm8750-sleep=1 sm8750-sleep-state=2'
        ' sm8750-llcc-island=0 sm8750-llcc-island-live=1'
        ' sm8750-sleep-hall-gpio=0'
        ' sm8750-gpu-suspend=1 native-ufs-suspend=1'
        ' sm8750-torch=2 sm8750-sensors=4 sm8750-rotate=3 keepsyms=1'
    )


def patch_keystore(path: Path) -> None:
    """Patch KeyStoreStandIn.o::unlockDevice (0x75dc..0x75e8) to call _y700_aks_unlock_device(fDevice, len, bag),
    and export 2 clean external aliases (_y700_aks_raw_device_unlock @ 0xa918, _y700_aks_raw_device_bag_user @ 0xa854)
    in Mach-O LC_DYSYMTAB extdef order so Y700Aks.o links with zero indirect calls."""
    b = bytearray(path.read_bytes())
    assert hashlib.sha256(b).hexdigest() == KEYSTORE_SHA, (path, hashlib.sha256(b).hexdigest())

    ncmds = struct.unpack_from('<I', b, 16)[0]
    off = 32
    seg_off = sym_off = dys_off = None
    for _ in range(ncmds):
        cmd, cmdsize = struct.unpack_from('<II', b, off)
        if cmd == 0x19:
            seg_off = off
        elif cmd == 0x2:
            sym_off = off
        elif cmd == 0xb:
            dys_off = off
        off += cmdsize
    assert seg_off is not None and sym_off is not None and dys_off is not None

    nsects = struct.unpack_from('<I', b, seg_off + 64)[0]
    text_sec_off = seg_off + 72
    assert b[text_sec_off:text_sec_off + 7] == b'__text\0'
    text_foff = struct.unpack_from('<I', b, text_sec_off + 48)[0]

    def rd(pc: int) -> int:
        return struct.unpack_from('<I', b, text_foff + pc)[0]

    def wr(pc: int, word: int) -> None:
        struct.pack_into('<I', b, text_foff + pc, word)

    # Verify exact original instructions in AppleKeyStoreUserClient::unlockDevice
    expected = {
        0x75dc: 0xf100027f,  # cmp  x19, #0x0
        0x75e0: 0x1a9f07e1,  # cset w1, ne
        0x75e4: 0xf9407280,  # ldr  x0, [x20, #0xe0] (this->fDevice)
        0x75e8: 0x94000000,  # bl   DeviceLock::unlock
    }
    for pc, insn in expected.items():
        assert rd(pc) == insn, f'KeyStoreStandIn.o {hex(pc)}: got {hex(rd(pc))}, want {hex(insn)}'

    # Pass (fDevice=x0, len=x19->x1, bag=[x21]->x2) to _y700_aks_unlock_device
    wr(0x75dc, 0xf94002a2)  # ldr x2, [x21]
    wr(0x75e0, 0xaa1303e1)  # mov x1, x19
    wr(0x75e4, 0xf9407280)  # ldr x0, [x20, #0xe0]
    wr(0x75e8, 0x94000000)  # bl _y700_aks_unlock_device

    # Update SYMTAB + DYSYMTAB: insert 2 external defined aliases at insert_idx = iextdef + nextdef (= iundef),
    # and append 1 external undefined symbol (_y700_aks_unlock_device) at the end.
    sy, nsyms, st, strsize = struct.unpack_from('<4I', b, sym_off + 8)
    assert sy + 16 * nsyms == st and len(b) == st + strsize
    ilocal, nlocal, iextdef, nextdef, iundef, nundef = struct.unpack_from('<6I', b, dys_off + 8)
    insert_idx = iextdef + nextdef
    assert insert_idx == iundef, (iextdef, nextdef, iundef)

    # Shift all external relocations with r_symbolnum >= insert_idx by +2 across ALL sections,
    # and retarget __text PC 0x75e8 to the new undefined symbol at index (nsyms + 2).
    new_undef_idx = nsyms + 2
    retargeted = 0
    for s_idx in range(nsects):
        s_off = seg_off + 72 + s_idx * 80
        s_reloff, s_nreloc = struct.unpack_from('<II', b, s_off + 56)
        for r_i in range(s_nreloc):
            r_pos = s_reloff + r_i * 8
            r_addr, r_info = struct.unpack_from('<II', b, r_pos)
            r_extern = (r_info >> 27) & 1
            r_sym = r_info & 0x00ffffff
            if s_idx == 0 and r_addr == 0x75e8 and (r_info >> 24) == 0x2d:
                struct.pack_into('<II', b, r_pos, r_addr, (r_info & 0xff000000) | new_undef_idx)
                retargeted += 1
            elif r_extern and r_sym >= insert_idx:
                struct.pack_into('<II', b, r_pos, r_addr, (r_info & 0xff000000) | (r_sym + 2))
    assert retargeted == 1, f'expected 1 retarget at 0x75e8, got {retargeted}'

    # Build new strings & symbol entries
    aliases = [
        (b'_y700_aks_raw_device_unlock\0', 0xa918),
        (b'_y700_aks_raw_device_bag_user\0', 0xa854),
    ]
    undef_label = b'_y700_aks_unlock_device\0'
    cur_str = strsize
    extdef_entries = bytearray()
    added_strings = bytearray()
    for label, addr in aliases:
        # n_strx, n_type=N_SECT|N_EXT (0x0f), n_sect=1 (__text), n_desc=0, n_value=addr
        extdef_entries.extend(struct.pack('<IBBHQ', cur_str, 0x0f, 1, 0, addr))
        added_strings.extend(label)
        cur_str += len(label)
    undef_entry = struct.pack('<IBBHQ', cur_str, 0x01, 0, 0, 0)
    added_strings.extend(undef_label)

    # Splice extdef_entries at sy + insert_idx * 16, append undef_entry at end of symtab, append strings
    sym_table = bytearray(b[sy:st])
    sym_table[insert_idx * 16:insert_idx * 16] = extdef_entries
    sym_table.extend(undef_entry)
    str_table = bytearray(b[st:]) + added_strings
    str_table.extend(bytes(-(sy + len(sym_table) + len(str_table)) % 8))

    b[sy:] = sym_table + str_table
    new_nsyms = nsyms + 3
    new_st = sy + len(sym_table)
    struct.pack_into('<4I', b, sym_off + 8, sy, new_nsyms, new_st, len(str_table))
    struct.pack_into('<6I', b, dys_off + 8, ilocal, nlocal, iextdef, nextdef + 2, iundef + 2, nundef + 1)

    path.write_bytes(b)

    # Audit patched object with llvm-nm and llvm-objdump
    nm_out = sp.check_output(['llvm-nm', str(path)], text=True)
    assert '000000000000a918 T _y700_aks_raw_device_unlock' in nm_out, nm_out
    assert '000000000000a854 T _y700_aks_raw_device_bag_user' in nm_out, nm_out
    rel_out = sp.check_output(['llvm-objdump', '-r', str(path)], text=True)
    assert any(l.split() == ['00000000000075e8', 'ARM64_RELOC_BRANCH26', '_y700_aks_unlock_device']
               for l in rel_out.splitlines()), 'missing 0x75e8 reloc'


def apply_torch_overlay() -> None:
    """Allow Sm8750Torch::setProperties from either root or the active local console user
    (kIOClientPrivilegeLocalUser), matching ErhaiBootMailbox so ErhaiStatus can toggle the flashlight."""
    tdir = display.k / 'Sm8750Torch'
    tobj = tdir / 'Y700TorchPriv.o'
    av.cc(here / 'torch_priv.cpp', tobj, ('-mgeneral-regs-only', '-fno-builtin'))
    verify_no_indirect_calls(tobj, require_pac_thread=False)
    av.patch(tdir / 'Sm8750Torch.o', TORCH_SHA, {}, {0x452c: 'y700_torch_has_privilege'})
    manifest = tdir / 'objects.json'
    objs = json.loads(manifest.read_text())
    assert not any('Y700TorchPriv' in x for x in objs)
    manifest.write_text(json.dumps(objs + ['/build/native-kexts/Sm8750Torch/Y700TorchPriv.o']))
    print('PASS Y700TorchPriv.o compiled, PAC-audited, and hooked into Sm8750Torch')


def apply_aks_overlay() -> None:
    aks_dir = display.k / 'ARMPlatformStandIn'
    aks_obj = aks_dir / 'Y700Aks.o'
    av.cc(here / 'aks_unlock.cpp', aks_obj, ('-mgeneral-regs-only', '-fno-builtin'))
    verify_no_indirect_calls(aks_obj, require_pac_thread=False)
    patch_keystore(aks_dir / 'KeyStoreStandIn.o')
    manifest = aks_dir / 'objects.json'
    objs = json.loads(manifest.read_text())
    assert not any('Y700Aks' in x for x in objs)
    manifest.write_text(json.dumps(objs + ['/build/native-kexts/ARMPlatformStandIn/Y700Aks.o']))
    print('PASS Y700Aks.o compiled, PAC-audited, and hooked into KeyStoreStandIn')


def apply_sdhc_overlay() -> None:
    rb_dir = display.k / 'NativeRamBlock'
    sd_obj = rb_dir / 'Y700Sdhc.o'
    av.cc(here / 'sdhc.cpp', sd_obj, ('-I', here, '-mgeneral-regs-only', '-fno-builtin'))
    verify_no_indirect_calls(sd_obj)
    patch_ramblock(rb_dir / 'NativeRamBlock.o')
    manifest = rb_dir / 'objects.json'
    objs = json.loads(manifest.read_text())
    assert not any('Y700Sdhc' in x for x in objs)
    manifest.write_text(json.dumps(objs + ['/build/native-kexts/NativeRamBlock/Y700Sdhc.o']))
    print('PASS Y700Sdhc.o compiled, PAC-audited, and hooked into NativeRamBlock')


def apply_board_overlay():
    refresh_build.apply_refresh_overlay()
    apply_sleep_overlay()
    apply_mic_overlay()
    apply_torch_overlay()
    apply_sdhc_overlay()
    apply_aks_overlay()


if __name__ == '__main__':
    firmware.build_board(here, apply_board_overlay, sleep_boot_args,
                         refresh_build.TAGS + (b'Y700Sdhc:', b'Y700Sdhc: suspend',
                         b'Y700Sdhc: resume ok', b'Legion Y700 TF ', b'SM8750 SDCC2 TF',
                         b'Y700Aks: empty-password', b'ADC1/ADC2 and DEC0/DEC1 active',
                         b'org.erhai.driver.Sm8750Torch', b'org.erhai.driver.Sm8750Sensors',
                         b'sm8750-torch=2', b'sm8750-sensors=4', b'sm8750-rotate=3'),
                         extra_modules=('Sm8750Torch', 'Sm8750Sensors'))
