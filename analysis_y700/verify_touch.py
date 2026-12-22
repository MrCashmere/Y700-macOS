"""Verify touch mapping in a Y700 Gen 4 v0.14.0 BOOT.BIN, without modifying it."""
import argparse
from hashlib import sha256
from pathlib import Path
from struct import unpack_from


def require(condition, message):
    if not condition:
        raise SystemExit("FAIL: " + message)


def check(path):
    data = path.read_bytes()
    print(f"{path}  sha256={sha256(data).hexdigest()}")
    kc_length, tree, seed, trust = unpack_from("<4I", data)
    require(len(data) == 1040 + kc_length + tree + seed + trust, "unexpected bundle layout")
    kc = data[1040:1040 + kc_length]
    anchor = bytes.fromhex("e983009129017fb24a0180522b008052ac999952c022803d")
    require(kc.count(anchor) == 1, "expected one v0.14.0 report() signature")
    start = kc.index(anchor) - 0x5520
    require(0 <= start < len(kc) - 0x5620, "invalid code bounds")

    def word(offset):
        return unpack_from("<I", kc, start + offset)[0]

    def mov_pair(offset, reg):
        lo, hi = word(offset), word(offset + 4)
        require((lo & 0xffe0001f) == (0x52800000 | reg) and
                (hi & 0xffe0001f) == (0x72a00000 | reg), f"unexpected instruction at {offset:#x}")
        return (lo >> 5 & 65535) | (hi >> 5 & 65535) << 16

    require(word(0x55f0) == 0x2a0103e0 and word(0x5604) == 0x29008c20,
            "unexpected panel orientation code")
    for offset, reg, limit in [(0x2c64, 14, 1903), (0x2c84, 1, 3039),
                               (0x2f64, 4, 1903), (0x2f90, 4, 3039),
                               (0x55b8, 1, 1903), (0x55dc, 1, 1903), (0x55e4, 3, 3039)]:
        require(word(offset) == (0x7100001f | (limit << 10) | (reg << 5)),
                f"incorrect axis limit at {offset:#x}")
    desc_start = bytes.fromhex("050d0904a1018501050d0922")
    require(kc.count(desc_start) == 1, "touch descriptor missing or duplicated")
    pos = kc.index(desc_start)
    desc = kc[pos:pos + 609]
    slots = desc.count(bytes.fromhex("469c0409308102466c0709318102"))
    print(f"HID physical size 1180 x 1900 (0.1 mm): {slots}/8")
    passed = slots == 8
    for name, maximum, down, move in [
        ("X", 1903, mov_pair(0x2f78, 20), mov_pair(0x2c40, 21)),
        ("Y", 3039, mov_pair(0x2da0, 23), mov_pair(0x2c4c, 23)),
    ]:
        def scale(value, magic):
            return value * 32767 * magic >> 38
        errors = sum(not (scale(v, down) == scale(v, move) == v * 32767 // maximum)
                     for v in range(maximum + 1))
        print(f"{name}: down={down:#010x} move={move:#010x} errors={errors}/{maximum+1} "
              f"down_max={scale(maximum, down)}")
        passed &= errors == 0
    require(passed, "unexpected touch mapping or stale descriptor")
    print("PASS: Y700 touch scale and descriptor")


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("boot", nargs="?", type=Path,
                        default=Path(__file__).resolve().parent / "touch_candidate" / "BOOT.BIN")
    check(parser.parse_args().boot)
