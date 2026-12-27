# SPDX-License-Identifier: LicenseRef-MITNC-1.0
"""Synthetic early display records. No firmware, installation or device access."""
from pathlib import Path
import re
import struct
import subprocess
import sys
import tempfile
import tomllib
import unittest

ROOT = Path(__file__).resolve().parents[1]
MAC = ROOT / "y700-macos"
sys.path[:0] = [str(ROOT), str(MAC / "boot/adt")]
from unixnu import devicetree as dt
from y700_ci import early_framebuffer as fb
from y700_esp.firmware import section


def gop(changes=(), extra=()):
    fields = {"native-gop-display": struct.pack("<I", 1),
              "compatible": b"paravirtualizedgraphics,gpu\0",
              "framebuffer-format": b"x8r8g8b8\0",
              "framebuffer-base": struct.pack("<Q", 0xfc800000),
              "framebuffer-size": struct.pack("<Q", 0x2b00000),
              "framebuffer-width": struct.pack("<I", 1904),
              "framebuffer-height": struct.pack("<I", 3040),
              "framebuffer-stride": struct.pack("<I", 7616)}
    fields.update(changes)
    return dt.node("gop-display", [(k, v) for k, v in fields.items() if v is not None] + list(extra))


def tree(*children, compatible=b"lenovo,elden\0qcom,sm8750\0"):
    return dt.node("device-tree", [("compatible", compatible)], children)


def arm(*children):
    return dt.node("arm-io", children=children)


def record(adt):
    # One-byte placeholders isolate the ADT from each other section.
    return struct.pack("<4I1024x", 1, len(adt), 1, 1) + b"K" + adt + b"RT"


def video(width=1904, height=3040, stride=7616, depth=32, base=0xfc800000, display=1):
    return struct.pack("<6Q", base, display, stride, width, height, depth)


class EarlyFramebuffer(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.ref = fb.reference()

    def test_darwin_loader_handoff(self):
        patch = (MAC / "firmware/erhai/uefi-erhai.patch").read_text()
        loader = (MAC / "boot/darwin/DarwinLoader.c").read_text()
        stores = section(loader, "    args->Video[0]", '    checkpoint(box, "DarwinBoot ADT ready')
        region = r'^\+  \{"Display_Reserved",\s*(0x[0-9a-fA-F]+), (0x[0-9a-fA-F]+),'
        (base, size), = re.findall(region, patch, re.M)
        definitions = [f"constexpr uint64_t base = {base}, size = {size};"]
        for field in ("Width", "Height", "ColorDepth"):
            key = "PcdFrameBuffer" + field
            value, = re.findall(r"^\+  gSiliciumPkgTokenSpaceGuid\." + key + r"\|(\d+)$", patch, re.M)
            definitions.append(f"constexpr uint32_t {key} = {value};")
        # Run just the loader's stores and the existing TM03 splash layout check.
        source = """#include <cstdio>
#include "y700_turnipmetal/DpExtTm03.h"
#include "y700-macos/boot/darwin/DarwinBoot/BootArgs.h"
#define FixedPcdGet32(key) (key)
""" + "\n".join(definitions) + """
int main() {
    DARWIN_BOOT_ARGS record{}, *args = &record;
    struct { uint64_t Address; } display{base};
""" + stores + """
    const auto &v = args->Video;
    if (!erhaidpext::validLayout(v[0], size, v[3], v[4], v[2], v[5])) return 1;
    return std::fwrite(v, sizeof(v), 1, stdout) == 1 ? 0 : 1;
}
"""
        with tempfile.TemporaryDirectory() as tmp:
            out = Path(tmp)
            (out / "Base.h").write_text("""#include <stdint.h>
using UINT16 = uint16_t;
using UINT32 = uint32_t;
using UINT64 = uint64_t;
using CHAR8 = char;
#define STATIC_ASSERT static_assert
#define OFFSET_OF __builtin_offsetof
""")
            subprocess.run(["clang++", "-std=c++20", "-Wall", "-Wextra", "-Werror", "-O1",
                            "-fsanitize=address,undefined", "-fno-sanitize-recover=all",
                            "-I", out, "-I", ROOT, "-x", "c++", "-", "-o", out / "handoff"],
                           input=source, text=True, check=True)
            fb.check_video(subprocess.check_output([out / "handoff"]), self.ref)

    def test_local_adt_declaration(self):
        table = tomllib.loads((MAC / "boards/erhai/gop.toml").read_text())
        node = dt.platform_node("gop-display", table["arm-io"]["gop-display"])
        fb.check_boot(record(tree(arm(node))), self.ref)

    def test_each_geometry_field(self):
        fb.check_video(video(), self.ref)
        fb.check_boot(record(tree(arm(gop()))), self.ref)
        for width, height, stride in [(1903, 3040, 7616), (1904, 3039, 7616),
                                      (1904, 3040, 7620), (1904, 3040, 7612),
                                      (3040, 1904, 12160), (3392, 2400, 13568)]:
            values = (width, height, stride)
            changes = {"framebuffer-" + key: struct.pack("<I", value)
                       for key, value in zip(("width", "height", "stride"), values, strict=True)}
            with self.subTest(video=values), self.assertRaises(ValueError):
                fb.check_video(video(*values), self.ref)
            with self.subTest(adt=values), self.assertRaises(ValueError):
                fb.check_boot(record(tree(arm(gop(changes)))), self.ref)

    def test_video_is_exact_handoff(self):
        for bad in (video(depth=16), video(display=0), video(base=0), video()[:-1], video() + b"\0",
                    video(stride=7616 + 2**32), record(tree(arm(gop())))):
            with self.subTest(size=len(bad)), self.assertRaises(ValueError):
                fb.check_video(bad, self.ref)

    def test_console_evidence(self):
        line = b"NativeGopDisplay: boot framebuffer 0xfc800000 1904x3040 row 7616 depth 32\n"
        fb.check_console(line, self.ref)
        for bad in (line.replace(b"7616", b"7620"), line.replace(b"1904", b"1903"),
                    line.replace(b"3040", b"3039"), line.replace(b"32", b"16"), line + line,
                    b"NativeGopDisplay: no console info; the ADT's framebuffer 0xfc800000 1904x3040 row 7616\n"):
            with self.subTest(line=bad), self.assertRaises(ValueError):
                fb.check_console(bad, self.ref)

    def test_adt_path_and_encoding(self):
        stride = "framebuffer-stride"
        duplicate = gop(extra=[(stride, struct.pack("<I", 7616))])
        other = dt.node("other", children=[gop()])
        fb.check_boot(record(tree(other, arm(gop()), compatible=b"K114cAP\0lenovo,elden\0qcom,sm8750\0")), self.ref)
        for bad in (tree(other), tree(arm(gop()), compatible=b"other\0"),
                    tree(arm(gop(), gop())), tree(arm(), arm(gop())), tree(arm(duplicate)),
                    tree(other, arm(gop({stride: None}))), tree(arm(gop({stride: struct.pack("<Q", 7616)}))),
                    tree(arm(gop({"framebuffer-base": bytes(8)}))),
                    tree(arm(gop({"framebuffer-size": bytes(8)}))),
                    tree(arm(gop({"framebuffer-format": b"rgb565\0"}))),
                    tree(arm(gop({"native-gop-display": bytes(4)})))):
            with self.subTest(size=len(bad)), self.assertRaises(ValueError):
                fb.check_boot(record(bad), self.ref)

    def test_structural_errors(self):
        adt = tree(arm(gop()))
        deep = dt.node("leaf")
        for _ in range(64):
            deep = dt.node("child", children=[deep])
        for bad in (tree(arm(gop()), deep), adt[:-1], adt + b"\0", adt.replace(b"name\0", b"x" * 5, 1),
                    adt[:8] + b"x"*32 + adt[40:], adt[:40] + b"\xff"*4 + adt[44:],
                    adt.replace(b"framebuffer-width\0\0", b"framebuffer-width\0x"),
                    struct.pack("<II", 0xffffffff, 0), struct.pack("<II", 0, 0xffffffff)):
            with self.subTest(size=len(bad)), self.assertRaises(ValueError):
                fb.check_boot(record(bad), self.ref)
        good = record(adt)
        for bad in (b"", good[:-1], good + b"x", good[:16] + b"x"*1024 + good[1040:],
                    struct.pack("<4I", 1, len(adt), 0, 2) + good[16:]):
            with self.subTest(size=len(bad)), self.assertRaises((fb.PackageError, ValueError)):
                fb.check_boot(bad, self.ref)

    def test_read_only_cli(self):
        with tempfile.TemporaryDirectory() as tmp:
            folder = Path(tmp).resolve()
            sample = folder / "video"
            sample.write_bytes(video())
            console = folder / "line"
            console.write_bytes(b"NativeGopDisplay: boot framebuffer 0xfc800000 1904x3040 row 7616 depth 32\n")
            wrong = folder / "wrong"
            wrong.write_bytes(video(stride=7620))
            link = folder / "link"
            link.symlink_to(sample)
            before = sample.stat()
            for kind, path, status in (("video", sample, 0), ("console", console, 0),
                                       ("video", wrong, 1), ("adt", sample, 1), ("video", link, 1),
                                       ("video", folder, 1), ("video", folder/"missing", 1)):
                with self.subTest(kind=kind, path=path):
                    result = subprocess.run([sys.executable, "-B", fb.__file__, kind, path],
                                            capture_output=True, text=True)
                    self.assertEqual(result.returncode, status, result.stderr)
                    self.assertNotIn("Traceback", result.stderr)
                    self.assertEqual("MATCH" in result.stdout, status == 0)
            self.assertEqual(sample.read_bytes(), video())
            self.assertEqual(sample.stat().st_mtime_ns, before.st_mtime_ns)
            self.assertEqual(set(folder.iterdir()), {link, sample, console, wrong})


if __name__ == "__main__":
    unittest.main()
