# SPDX-License-Identifier: LicenseRef-MITNC-1.0
"""Read-only TB322FC stock geometry and self-contained system disk validation."""
import hashlib
import json
from pathlib import Path
import struct
import sys
import zlib

from fetch import SRC, check, sha

sys.path.insert(0, str(SRC/"y700-macos/image"))
import packed_ramdisk
import system_disk
import trust_gate

BLOCK = 4096
GIB = 2**30 // BLOCK
LOGICAL = 208718004224
PAGES = LOGICAL // BLOCK
BITMAP = system_disk.bitmap_blocks(PAGES)
FIRST = 5972392
RAM = (12, 16)
MODELS = {256: 61935616, 512: 123871232, 1024: 247742464}
# Hash only partition types, starts and names, excluding disk/partition IDs.
SCHEMAS = {
    0: "2d9912c78ef04d8525f327b76350e615f68f117430cf4cb1168b040903894bb2",
    4: "3e0635fb5cb96c890bf08cb46a11e1212837d1a6f3fa23bf7dabc24803a1ce9f",
}
LAYOUT = "4bcefbf21ef612fb656d532a0c55327853a544b7dafb69fcd21db3cd6aa7fc8f"
MAP = "409fbd92d40f7908c73d2fe45ea16d5ecd9822d4da7a0ddb077c5ef31cb4c61d"
BLANK = "2daeb1f36095b44b318410b3f4e8b5d989dcc7bb023d1426c492dab0a3053e74"


def regular(path, length):
    check(path.is_file() and not path.is_symlink() and path.stat().st_size == length,
          "missing or wrong size: "+path.name)
    return path


def checked(path, length, digest):
    check(sha(regular(path, length)) == digest, "digest mismatch: "+path.name)
    return path


def header(buf, primary, count):
    off = BLOCK if primary else 4*BLOCK
    raw = bytearray(buf[off:off+92])
    sig, ver, size, crc, zero, here, other, first, last, guid, start, n, width, table_crc = (
        struct.unpack("<8sIIIIQQQQ16sQIII", raw))
    raw[16:20] = bytes(4)
    check((sig, ver, size, zero) == (b"EFI PART", 65536, 92, 0)
          and zlib.crc32(raw) == crc, "GPT header or CRC")
    total = (other if primary else here)+1
    check((first, last, n, width) == (6, total-6, count, 128)
          and (here, other, start) == ((1, total-1, 2) if primary else (total-1, 1, total-5))
          and any(guid), "GPT geometry")
    pos = 2*BLOCK if primary else 0
    table = buf[pos:pos+n*width]
    check(len(table) == n*width and zlib.crc32(table) == table_crc, "GPT table or CRC")
    return total, guid, table


def stock(folder, lun):
    def read(prefix, size):
        return regular(folder/f"{prefix}{lun}.bin", size*BLOCK).read_bytes()
    n = {0: 32, 4: 96}[lun]
    primary = header(read("primary", 6), True, n)
    check(header(read("secondary", 5), False, n) == primary, "inconsistent backup GPT")
    total, _, table = primary
    rows = [table[i:i+128] for i in range(0, len(table), 128)]
    schema = b"".join(r[:16]+r[32:40]+r[56:] for r in rows)
    check(hashlib.sha256(schema).hexdigest() == SCHEMAS[lun], "unexpected stock layout")
    end = 5
    ids = set()
    for row in rows:
        if not any(row):
            continue
        name = row[56:].decode("utf-16-le").rstrip("\0")
        start, stop = struct.unpack_from("<QQ", row, 32)
        ident = row[16:32]
        check(any(ident) and ident not in ids and end < start <= stop <= total-6,
              "invalid partition range or partition ID")
        ids.add(ident)
        if name == "boot_a":
            check((start, stop) == (113318, 137893), "unexpected boot partition")
        if name == "userdata":
            check((start, stop) == (FIRST, total-6), "expected intact stock userdata")
        end = stop
    check(end == total-6 and (not lun or total == 1048576), "unexpected final LBA")
    return total


def capacity(total):
    matches = [gb for gb in MODELS if gb*10**9*0.9 <= total*BLOCK <= gb*10**9*1.05]
    check(len(matches) == 1, "unsupported LUN0 capacity")
    return matches[0]


def budget(total):
    # Allocate a fixed-size v4 disk. Never stretch an APFS seed to match the SKU.
    store = 1 + BITMAP + PAGES
    check(system_disk.store_pages(store*BLOCK) == PAGES, "store capacity")
    esp, nvram = GIB, 8*2**20//BLOCK
    remaining = total-5-FIRST-esp-nvram-store
    check(remaining >= 16*GIB, "insufficient space for stock layout and macOS")
    return dict(lun0_blocks=total, macos_blocks=store, esp_blocks=esp,
                nvram_blocks=nvram, unassigned_userdata_blocks=remaining)


def matrix(samples):
    for gb, total in samples.items():
        check(capacity(total) == gb, "GPT filed under incorrect capacity")
    return [dict(ram_gb=ram, storage_gb=gb, geometry="stock-gpt" if gb in samples else "model",
                 hardware_tested=False, **budget(samples.get(gb, nominal)))
            for gb, nominal in MODELS.items() for ram in RAM]


def seed(boot):
    _, _, rd, _ = trust_gate.payload(boot)
    data, _ = packed_ramdisk.split(rd)
    check(data == struct.pack("<8sIIQQ", b"DBRDISK1", 1, BLOCK, LOGICAL, 0),
          "system disk does not match boot data seed")


def disk(folder):
    layout = folder/"layout.json"
    check(layout.is_file() and not layout.is_symlink() and sha(layout) == LAYOUT, "unknown system layout")
    meta = json.loads(layout.read_bytes())
    check(meta["logical"] == LOGICAL and len(meta["segments"]) == 28, "system geometry")
    bitmap = checked(folder/"pages.bin", BITMAP*BLOCK, MAP).read_bytes()
    bits = int.from_bytes(bitmap, "little")
    check(bits.bit_length() <= PAGES and bits.bit_count() == meta["present"], "system bitmap")
    checked(folder/"macos_nvram.bin", 8*2**20, BLANK)
    end = 0
    covered = 0
    for i, (start, count, name, digest) in enumerate(meta["segments"]):
        check(name == f"macos_seg_{i:03}.bin" and end <= start < start+count <= PAGES,
              "invalid system segment")
        checked(folder/name, count*BLOCK, digest)
        end = start+count
        covered += ((bits >> start) & ((1 << count)-1)).bit_count()
    check(covered == meta["present"], "system disk has unmapped pages")
    return meta
