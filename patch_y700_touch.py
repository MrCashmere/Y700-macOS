#!/usr/bin/env python3
"""Adapt ErhaiTouch (Nt36536.o, unrotated portrait 1904x3040) and ErhaiAdsp (Sm8750Adsp.o, 0x3a80000) for Y700 Gen 4."""
import hashlib
import shutil
import struct
import subprocess
from pathlib import Path

PROJECT = Path(__file__).resolve().parent
REPO = PROJECT / "y700-macos"
BUILD = Path("/root/y700-build")
Y700_RAW_FW = PROJECT / "backups/touch_fw/novatek_ts_csot_3k_fw.bin"
DST_FW = REPO / "firmware/vendor/erhai/novatek/nt36536-xn242.bin"
BAK_FW = PROJECT / "backups/touch_fw/erhai_orig_nt36536-xn242.bin"
LOCK_TOML = REPO / "pins/vendor-firmware.lock.toml"

def macho_text_offset(data: bytes) -> int:
    magic, _, _, _, ncmds, _, _, _ = struct.unpack_from("<8I", data, 0)
    assert magic == 0xFEEDFACF
    pos = 32
    for _ in range(ncmds):
        cmd, cmdsize = struct.unpack_from("<2I", data, pos)
        if cmd == 0x19:
            nsects = struct.unpack_from("<I", data, pos + 64)[0]
            spos = pos + 72
            for _ in range(nsects):
                sectname = data[spos:spos+16].split(b"\0", 1)[0].decode()
                segname = data[spos+16:spos+32].split(b"\0", 1)[0].decode()
                _, _, foff = struct.unpack_from("<QQI", data, spos + 32)
                if segname == "__TEXT" and sectname == "__text":
                    return foff
                spos += 80
        pos += cmdsize
    raise RuntimeError("No __TEXT,__text section found")

# ARM64 encoders
def movz_w(rd, imm16): return 0x52800000 | ((imm16 & 0xffff) << 5) | (rd & 31)
def movz_w16(rd, imm16): return 0x52a00000 | ((imm16 & 0xffff) << 5) | (rd & 31)
def movk_w16(rd, imm16): return 0x72a00000 | ((imm16 & 0xffff) << 5) | (rd & 31)
def cmp_w(rn, imm12): return 0x7100001f | ((imm12 & 0xfff) << 10) | ((rn & 31) << 5)
def stp_w_off(rt1, rt2, rn, off_bytes):
    assert off_bytes % 4 == 0
    imm7 = (off_bytes // 4) & 0x7f
    return 0x29000000 | (imm7 << 15) | ((rt2 & 31) << 10) | ((rn & 31) << 5) | (rt1 & 31)
NOP = 0xd503201f

# ============================================================
# 1. Touch firmware + Nt36536.o (unrotated portrait 1904x3040)
# ============================================================
raw = Y700_RAW_FW.read_bytes()
assert len(raw) == 253952
padded = raw + bytes(258048 - len(raw))
y700_sha = hashlib.sha256(padded).digest()
y700_sha_hex = y700_sha.hex()
old_sha_hex = "3e3596895975b28459b1937ea35c819b96386b82cbdcc9c61592af8488db702b"

if not BAK_FW.is_file() and DST_FW.is_file():
    shutil.copyfile(DST_FW, BAK_FW)
DST_FW.write_bytes(padded)
lt = LOCK_TOML.read_text()
if old_sha_hex in lt:
    LOCK_TOML.write_text(lt.replace(old_sha_hex, y700_sha_hex))

OBJ = BUILD / "native-kexts/ErhaiTouch/Nt36536.o"
OBJ_BAK = BUILD / "native-kexts/ErhaiTouch/Nt36536.o.erhai_orig"
if not OBJ_BAK.is_file():
    shutil.copyfile(OBJ, OBJ_BAK)
data = bytearray(OBJ_BAK.read_bytes())
text_off = macho_text_offset(data)

erhai_dig = bytes.fromhex(old_sha_hex)
assert data.count(erhai_dig) == 1
dig_off = data.index(erhai_dig)
data[dig_off:dig_off + 32] = y700_sha

ilm_off, ilm_addr, ilm_sz_m1, dlm_off, dlm_addr, dlm_sz_m1, crc0, crc1 = struct.unpack_from("<8I", raw, 0)
hdr0_addr = struct.unpack_from("<I", raw, 0x0f0)[0]
ilm_sz, dlm_sz = ilm_sz_m1 + 1, dlm_sz_m1 + 1
assert ilm_sz == 0x1fc2c and dlm_sz == 0x158c0 and hdr0_addr == 0x1158c0

# Unrotated Portrait output:
#   report() writes px = x_p (0..1903), py = y_p (0..3039)
#   processContacts() scales px (first field!) by 1903 (MAGIC_W), py (second field!) by 3039 (MAGIC_H)
#   WindowServer rotates (u, v) by display rotation (270 deg -> (v, 1-u)) -> 1:1 exact in ALL orientations!
MAGIC_W = (1 << 38) // 1903 + 1  # 0x089c0c61
MAGIC_H = (1 << 38) // 3039 + 1  # 0x056428c6
assert (1903 * 32767 * MAGIC_W) >> 38 == 32767
assert (3039 * 32767 * MAGIC_H) >> 38 == 32767

touch_patches = [
    # download() SRAM partitions & CRCs
    (0x4538, 0x529f489a, movz_w(26, (ilm_sz - 0x400) & 0xffff), "ILM size-0x400 low16"),
    (0x4540, 0x528b3ef9, movz_w(25, (dlm_sz - 1) & 0xffff),     "DLM size-1 low16"),
    (0x45a4, 0x528c75c8, movz_w(8, crc0 & 0xffff),              "ILM crc0 low16"),
    (0x45a8, 0x72b4d708, movk_w16(8, crc0 >> 16),               "ILM crc0 hi16"),
    (0x45f8, 0x5295afc8, movz_w(8, crc1 & 0xffff),              "DLM crc1 low16"),
    (0x45fc, 0x72bbe288, movk_w16(8, crc1 >> 16),               "DLM crc1 hi16"),
    (0x4680, 0x528abf19, movz_w(25, (dlm_sz - 0x400) & 0xffff), "DLM loop bound low16"),
    (0x46b4, 0x528b3f15, movz_w(21, hdr0_addr & 0xffff),        "HDR0/1 base w21 low16"),
    (0x46c0, 0x528b3f01, movz_w(1, hdr0_addr & 0xffff),         "HDR0 addr w1 low16"),

    # injectWrite() bounds (portrait: px < 1904, py <= 3039)
    (0x2360, 0x712582ff, cmp_w(23, 1904), "injectWrite cmp 1904"),
    (0x236c, 0x7134fe9f, cmp_w(20, 1903), "injectWrite px <= 1903"),
    (0x2374, 0x712582bf, cmp_w(21, 3040), "injectWrite py < 3040"),

    # processContacts() screenScale #1:
    #   first field (w14 = px = x_p): max = 1903 (w7),  magic = MAGIC_W (w21)
    #   second field (w1 = py = y_p): max = 3039 (w22), magic = MAGIC_H (w23)
    (0x2c3c, 0x5281a7e7, movz_w(7, 1903),             "processContacts px max=1903"),
    (0x2c40, 0x529c9335, movz_w(21, MAGIC_W & 0xffff),"processContacts px magic_w low16"),
    (0x2c44, 0x72a09a95, movk_w16(21, MAGIC_W >> 16), "processContacts px magic_w hi16"),
    (0x2c48, 0x52812bf6, movz_w(22, 3039),            "processContacts py max=3039"),
    (0x2c4c, 0x528b5d77, movz_w(23, MAGIC_H & 0xffff),"processContacts py magic_h low16"),
    (0x2c50, 0x72a0da97, movk_w16(23, MAGIC_H >> 16), "processContacts py magic_h hi16"),
    (0x2c64, 0x7134fddf, cmp_w(14, 1903),             "processContacts clamp px=1903"),
    (0x2c84, 0x71257c3f, cmp_w(1, 3039),              "processContacts clamp py=3039"),

    # processContacts() screenScale #2 (new touch-down loop reloads w23 at 0x2da0!):
    #   first field (w4 = px = x_p): max = 1903 (w20), magic = MAGIC_W (w20)
    #   second field (w6 -> w4 = py = y_p): max = 3039 (w6), magic = MAGIC_H (w23, reloaded at 0x2da0!)
    (0x2da0, 0x528b5d77, movz_w(23, MAGIC_H & 0xffff),"processContacts2 py magic_h low16 (reload!)"),
    (0x2da4, 0x72a0da97, movk_w16(23, MAGIC_H >> 16), "processContacts2 py magic_h hi16 (reload!)"),
    (0x2f64, 0x7134fc9f, cmp_w(4, 1903),              "processContacts2 clamp px=1903"),
    (0x2f68, 0x5281a7f4, movz_w(20, 1903),            "processContacts2 px max=1903"),
    (0x2f78, 0x529c9334, movz_w(20, MAGIC_W & 0xffff),"processContacts2 px magic_w low16"),
    (0x2f7c, 0x72a09a94, movk_w16(20, MAGIC_W >> 16), "processContacts2 px magic_w hi16"),
    (0x2f90, 0x71257c9f, cmp_w(4, 3039),              "processContacts2 clamp py=3039"),
    (0x2f94, 0x52812be6, movz_w(6, 3039),             "processContacts2 py max=3039"),

    # report(): bounds x_p <= 1903, y_p <= 3039, and emit UNROTATED (x_p, y_p) instead of (y_p, 1903 - x_p)!
    # NOTE: 0x55f4 `umaddl x1, w2, w14, x15` overwrites x1 with &pts[count], so save w1 (x_p) into w0 at 0x55f0 first!
    (0x5538, 0x52812bed, movz_w(13, 1903),            "report width-1=1903"),
    (0x55b8, 0x71257c3f, cmp_w(1, 1903),              "report wide x_p <= 1903"),
    (0x55dc, 0x71257c3f, cmp_w(1, 1903),              "report 12b x_p <= 1903"),
    (0x55e4, 0x7134fc7f, cmp_w(3, 3039),              "report y_p <= 3039"),
    (0x55f0, 0x4b0101a0, 0x2a0103e0,                  "report mov w0, w1 (save x_p before x1 clobber)"),
    (0x5604, 0x29008023, stp_w_off(0, 3, 1, 4),       "report stp w0, w3, [x1, #4] (unrotated px=x_p, py=y_p)"),
]

for vaddr, exp, new, desc in touch_patches:
    foff = text_off + vaddr
    got = struct.unpack_from("<I", data, foff)[0]
    assert got == exp, f"Touch mismatch at {hex(vaddr)} ({desc}): got {hex(got)}, exp {hex(exp)}"
    struct.pack_into("<I", data, foff, new)

# Also update kScreenDescriptor Physical Maximum X/Y in all 8 finger slots:
# Erhai landscape (2740, 1930) [0.1 mm] -> Y700 portrait (1180, 1900) [0.1 mm]
desc_idx = data.index(bytes.fromhex("050d0904a1018501"))
phys_patched = 0
for i in range(desc_idx, desc_idx + 609):
    if data[i] == 0x46 and data[i + 3] == 0x09 and data[i + 4] == 0x30:
        assert struct.unpack_from("<H", data, i + 1)[0] == 2740
        struct.pack_into("<H", data, i + 1, 1180)
        phys_patched += 1
    elif data[i] == 0x46 and data[i + 3] == 0x09 and data[i + 4] == 0x31:
        assert struct.unpack_from("<H", data, i + 1)[0] == 1930
        struct.pack_into("<H", data, i + 1, 1900)
        phys_patched += 1
assert phys_patched == 16, f"Expected 16 PhysMax entries, patched {phys_patched}"

OBJ.write_bytes(data)
print(f"==> Patched {OBJ} ({len(touch_patches)} verified ARM64 instructions + 8x PhysMax 1180x1900: unrotated 1904x3040 portrait)")

for s, e in [(0x55dc, 0x560c), (0x2c3c, 0x2c54)]:
    out = subprocess.check_output(["llvm-objdump", "-d", f"--start-address={s}", f"--stop-address={e}", str(OBJ)], text=True)
    for l in out.splitlines():
        if ":" in l and not l.startswith("/"):
            print("  TOUCH VERIFY:", l.strip())

# ============================================================
# 2. Patch ErhaiAdsp (Sm8750Adsp.o): adspslpi size 0x5080000 -> 0x3a80000
# ============================================================
ADSP_O = BUILD / "native-kexts/ErhaiAdsp/Sm8750Adsp.o"
ADSP_BAK = BUILD / "native-kexts/ErhaiAdsp/Sm8750Adsp.o.erhai_orig"
if not ADSP_BAK.is_file():
    shutil.copyfile(ADSP_O, ADSP_BAK)
ad = bytearray(ADSP_BAK.read_bytes())
ad_off = macho_text_offset(ad)
foff = ad_off + 0x2ce4
got = struct.unpack_from("<I", ad, foff)[0]
assert got == 0x52a0a104, f"ADSP mismatch at 0x2ce4: got {hex(got)}"
new_adsp = movz_w16(4, 0x3a8)  # mov w4, #0x3a80000
struct.pack_into("<I", ad, foff, new_adsp)
ADSP_O.write_bytes(ad)
print(f"==> Patched {ADSP_O} at 0x2ce4: {hex(got)} -> {hex(new_adsp)} (adspslpi 0x5080000 -> 0x3a80000)")
out = subprocess.check_output(["llvm-objdump", "-d", "--start-address=0x2cdc", "--stop-address=0x2cf0", str(ADSP_O)], text=True)
for l in out.splitlines():
    if ":" in l and not l.startswith("/"):
        print("  ADSP VERIFY:", l.strip())

# Only remove kernelcollection-persistent.bin (keep project.img cached -> 3x faster!)
kc = BUILD / "kernelcollection-persistent.bin"
if kc.is_file():
    kc.unlink()
    print("==> Removed stale kernelcollection-persistent.bin (keeping cached project.img!)")
