# SPDX-License-Identifier: LicenseRef-MITNC-1.0
"""Read one TB322FC geometry record. An ADT match cannot establish the boot console mode."""
import argparse
import mmap
import os
from pathlib import Path
import re
import stat
import struct
import subprocess
import sys
import tomllib

sys.path.insert(0, str(Path(__file__).resolve().parents[1]))
from UniToolKit.unitoolkit.packaging import PackageError, validate_boot
from y700_ci import elden


def reference():
    board, gop = elden.snapshot(elden.source(), elden.manifest(), [elden.BOARD, elden.GOP])
    active = tomllib.loads(board.decode())["display"]["panel"]["active"]
    display = tomllib.loads(gop.decode())["arm-io"]["gop-display"]
    ref = {key: display[kind]["framebuffer-" + key]
           for kind, keys in (("u32", ("width", "height", "stride")), ("u64", ("base", "size")))
           for key in keys}
    if (active != [ref["width"], ref["height"]] or display["string"]["framebuffer-format"] != "x8r8g8b8"
            or ref["stride"] != ref["width"] * 4 or ref["stride"] * ref["height"] > ref["size"]):
        raise ValueError("inconsistent pinned panel and GOP")
    return ref


def check_console_fields(ref, base, width, height, stride, depth):
    # NativeGopDisplay.cpp readFramebuffer() requires a 32-bit linear console.
    if depth != 32:
        raise ValueError("wrong console depth")
    for key, value in (("base", base), ("width", width), ("height", height), ("stride", stride)):
        if value != ref[key]:
            raise ValueError("wrong console " + key)


def check_video(data, ref):
    # DarwinBoot/BootArgs.h and DarwinLoader.c:406-411. Only the isolated Video field.
    if len(data) != 48:
        raise ValueError("expected exactly six little-endian u64 Video fields")
    base, display, stride, width, height, depth = struct.unpack("<6Q", data)
    if display != 1:
        raise ValueError("wrong DarwinLoader display flag")
    check_console_fields(ref, base, width, height, stride, depth)


def check_console(data, ref):
    # Only the successful getConsoleInfo() line, never the ADT fallback or a whole log.
    match = re.fullmatch(rb"NativeGopDisplay: boot framebuffer (0x[0-9a-f]+) "
                         rb"([0-9]+)x([0-9]+) row ([0-9]+) depth ([0-9]+)\n?", data)
    if not match:
        raise ValueError("expected one NativeGopDisplay boot framebuffer line")
    base, *values = match.groups()
    check_console_fields(ref, int(base, 16), *map(int, values))


def check_tree(data, start, length, expected):
    # DarwinBoot.c AdtNode and boot/adt/unixnu/devicetree.py node(). Keep only
    # offsets for relevant properties. No need to read other property values.
    cursor, limit = start, start + length
    path = (b"device-tree\0", b"arm-io\0", b"gop-display\0")
    seen = set()

    def visit(depth, parent_matches):
        nonlocal cursor
        if depth > 64 or cursor + 8 > limit:
            raise ValueError("invalid ADT node")
        count, children = struct.unpack_from("<II", data, cursor)
        cursor += 8
        props = {}
        for _ in range(count):
            if cursor + 36 > limit:
                raise ValueError("truncated ADT property")
            raw, size = struct.unpack_from("<32sI", data, cursor)
            cursor += 36
            key, nul, padding = raw.partition(b"\0")
            end = cursor + size
            if not nul or not key or any(padding) or key in props or end > limit:
                raise ValueError("invalid or duplicate ADT property")
            if key == b"name" or key in expected:
                props[key] = (cursor, end)
            cursor += (size + 3) & ~3
        first, last = props.get(b"name", (0, 0))
        if cursor > limit or last - first < 2 or data.find(b"\0", first, last) != last - 1:
            raise ValueError("invalid ADT node name or padding")
        matches = (parent_matches and depth < len(path) and last - first == len(path[depth])
                   and data[first:last] == path[depth])
        if matches:
            if depth in seen:
                raise ValueError("ambiguous ADT display path")
            seen.add(depth)
            if depth == 0:
                lo, hi = props.get(b"compatible", (0, 0))
                ids = b"\0" + data[lo:hi]
                if not ids.endswith(b"\0") or b"\0lenovo,elden\0" not in ids or b"\0qcom,sm8750\0" not in ids:
                    raise ValueError("unexpected ADT board")
            elif depth == len(path) - 1:
                for key, value in expected.items():
                    lo, hi = props.get(key, (0, 0))
                    if hi - lo != len(value) or data[lo:hi] != value:
                        raise ValueError("missing or wrong ADT " + key.decode())
        for _ in range(children):
            visit(depth + 1, matches)

    visit(0, True)
    if cursor != limit or len(seen) != len(path):
        raise ValueError("trailing ADT data or missing /arm-io/gop-display")


def check_boot(data, ref):
    kernel, length, _, _ = validate_boot(data)
    if data.find(b"\0", 16, 1040) < 0:
        raise ValueError("unterminated DarwinBoot command line")
    expected = {b"native-gop-display": struct.pack("<I", 1),
                b"compatible": b"paravirtualizedgraphics,gpu\0",
                b"framebuffer-format": b"x8r8g8b8\0"}
    for key, value in ref.items():
        expected[b"framebuffer-" + key.encode()] = struct.pack("<Q" if key in ("base", "size") else "<I", value)
    check_tree(data, 1040 + kernel, length, expected)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("kind", choices=("video", "console", "adt"),
                        help="isolated Video[6], one sanitized console line, or BOOT.BIN for ADT only")
    parser.add_argument("file", type=Path, help="existing regular file, no symlinks")
    args = parser.parse_args()
    # BootArgs.h:16, LogLine.h:29-33 and y700_ota/Bundle.swift:65-66.
    check, limit = {"video": (check_video, 48), "console": (check_console, 256),
                    "adt": (check_boot, 300 << 20)}[args.kind]
    path = args.file.absolute()
    try:
        ref = reference()
        if not path.is_file() or path.resolve(strict=True) != path:
            raise ValueError("expected a direct regular file")
        with os.fdopen(os.open(path, os.O_RDONLY | os.O_NOFOLLOW | os.O_NONBLOCK), "rb") as stream:
            info = os.fstat(stream.fileno())
            if not stat.S_ISREG(info.st_mode) or not 0 < info.st_size <= limit:
                raise ValueError("invalid file type or size")
            with mmap.mmap(stream.fileno(), info.st_size, access=mmap.ACCESS_READ) as data:
                check(data, ref)
    except (OSError, subprocess.CalledProcessError):
        sys.exit(f"FAIL {args.kind} geometry: cannot read input or pinned board")
    except (PackageError, ValueError, KeyError) as exc:
        sys.exit(f"FAIL {args.kind} geometry: {exc}")
    print(f"MATCH {args.kind} geometry only: {ref['width']}x{ref['height']} stride {ref['stride']} bytes")


if __name__ == "__main__":
    main()
