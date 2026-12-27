# SPDX-License-Identifier: BSD-2-Clause-Patent
"""Check only the live FDT memory reader, using synthetic trees and host Clang."""
import json
from pathlib import Path
import runpy
import struct
import subprocess
import tempfile
import unittest

REPO = Path(__file__).resolve().parents[1] / 'y700-macos'
DARWIN = REPO / 'boot/darwin'
FIXTURES = runpy.run_path(str(REPO / 'tests/boot/test_dynamic_memory.py'))
MEMORY = FIXTURES['MEMORY']
build_fdt, u32, reg_pairs = (FIXTURES[k] for k in ('build_fdt', 'u32', 'reg_pairs'))


def tree(gib=12, copies=1, depth=2):
    # Same low and high banks as the synthetic layouts in test_dynamic_memory.py.
    low, high = (0x80000000, 2 << 30), (0x880000000, (gib - 2) << 30)
    cells = [('#address-cells', u32(2)), ('#size-cells', u32(2))]
    children = [
        ('ddr-regions', [('region0', reg_pairs(low)), ('region1', reg_pairs(high))], []),
        ('memory', [('reg', reg_pairs(low, high)), ('device_type', b'memory\0')], []),
        ('reserved-memory', cells, [
            ('hole', [('reg', reg_pairs((0x900000000, 0x200000)))], []),
            ('off', [('reg', reg_pairs(high)), ('status', b'disabled\0')], []),
        ]),
    ]
    # The builder interns keys. No memory role compares this key past its first byte.
    extra = [(f'leaf{i}', [('unused', b'x')], []) for i in range(copies)]
    for _ in range(depth - 2):
        extra = [('bus', [], extra)]
    return build_fdt(('', cells, children + extra), mem_reserves=[(0xa00000000, 0x10000)])


def word(blob, offset, value):
    return blob[:offset] + u32(value) + blob[offset + 4:]


class FdtRead(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        work = tempfile.TemporaryDirectory()
        cls.addClassCleanup(work.cleanup)
        out = Path(work.name)
        (out / 'ErhaiBoardReserved.h').write_text(MEMORY['render_board_reserved_header']())
        cls.exe = out / 'parse'
        cls.path = out / 'synthetic.dtb'
        cc = ['clang', '-std=c11', '-Wall', '-Wextra', '-Werror', '-O1',
              '-fsanitize=address,undefined', '-fno-sanitize-recover=all', '-I', DARWIN, '-I', out]
        subprocess.run([*cc, '-fsanitize-coverage=trace-pc-guard,trace-loads',
                        '-c', DARWIN / 'ErhaiMemoryFdt.c', '-o', out / 'reader.o'], check=True)
        subprocess.run([*cc, Path(__file__).with_suffix('.c'), out / 'reader.o', '-o', cls.exe], check=True)

    def parse(self, blob):
        return json.loads(subprocess.check_output([self.exe, str(len(blob))], input=blob))

    def test_shared_name_terminator_read_once(self):
        for copies in (1, 32):
            with self.subTest(copies=copies):
                blob = tree(copies=copies)
                self.assertTrue(blob.endswith(b'unused\0'))
                result = self.parse(blob)
                self.assertTrue(result['ok'])
                self.assertEqual(result['loads'], 1)

    def test_layout_with_nops_and_deep_ignored_properties(self):
        for gib, depth in ((12, 16), (16, 256)):
            with self.subTest(gib=gib, depth=depth):
                blob = tree(gib=gib, depth=depth)
                start, strings = struct.unpack_from('>II', blob, 8)
                # NOPs before the root and between its final child and END_NODE.
                body = u32(4) + blob[start:strings - 8] + u32(4) * 2 + blob[strings - 8:strings]
                blob = blob[:start] + body + blob[strings:]
                blob = word(blob, 4, len(blob))
                blob = word(blob, 12, start + len(body))
                blob = word(blob, 36, len(body))
                self.path.write_bytes(blob)
                extracted = MEMORY['extract'](self.path)
                expected = MEMORY['physical_layout'](extracted['banks'], extracted['granted'], extracted['reserved'])
                actual = self.parse(blob)
                self.assertTrue(actual['ok'])
                self.assertEqual(actual['size'], len(blob))
                self.assertEqual(actual['dram'], gib << 30)
                # The fixed ramoops range ends the 12 GiB bank and splits the 16 GiB bank.
                holes = [[0x900000000, 0x900200000], [0xa00000000, 0xa00010000]]
                if gib == 16:
                    base, length, _ = MEMORY['board_reserved_regions']()
                    holes.append([base, base + length])
                self.assertEqual(actual['excluded'], holes)
                for key in ('banks', 'main', 'outside', 'excluded'):
                    self.assertEqual(actual[key], expected[key], key)

    def test_shared_suffix_and_unreferenced_tail(self):
        blob = tree(copies=2)
        strings, = struct.unpack_from('>I', blob, 12)
        key = blob.index(b'unused\0', strings) - strings
        second = blob.rindex(u32(3) + u32(1) + u32(key), 0, strings) + 8
        # Earlier names and suffixes remain valid even with a non-NUL unused tail.
        blob += b'x'
        tail = len(blob) - strings - 1
        blob = word(word(blob, 4, len(blob)), 32, tail + 1)
        for offset in (0, key + 2, tail - 1):
            self.assertTrue(self.parse(word(blob, second, offset))['ok'])
        self.assertFalse(self.parse(word(blob, second, tail))['ok'])

    def test_alignment_of_intact_blocks(self):
        blob = tree()
        start, strings, reserves = struct.unpack_from('>III', blob, 8)
        # Move the bytes with their offsets so that only alignment can reject them.
        shifted = blob[:start] + bytes(1) + blob[start:]
        shifted = word(word(shifted, 4, len(shifted)), 12, strings + 1)
        self.assertFalse(self.parse(word(shifted, 8, start + 1))['ok'])
        shifted = blob[:reserves] + bytes(1) + blob[reserves:start] + bytes(3) + blob[start:]
        shifted = word(word(shifted, 4, len(shifted)), 12, strings + 4)
        shifted = word(shifted, 8, start + 4)
        self.assertFalse(self.parse(word(shifted, 16, reserves + 1))['ok'])

    def test_structure_checks_apply_beyond_semantic_depth(self):
        blob = tree(depth=17)
        _, _, start, strings, _, _, _, _, names, size = struct.unpack_from('>10I', blob)
        prop = blob.index(u32(3) + u32(1) + u32(names - len(b'unused\0')), start, strings)
        cases = {
            'unterminated key': word(blob, 32, names - 1),
            'bad key offset': word(blob, prop + 8, names),
            'short property header': word(blob, 36, prop + 11 - start),
            'short property padding': word(blob, 36, prop + 13 - start),
            'oversize property': word(blob, prop + 4, strings - prop),
            'missing end': word(blob, 36, size - 4),
            'NOP without end': word(blob, strings - 4, 4),
            'open node at end': word(blob, strings - 8, 4),
            'unknown tag': word(blob, prop, 0),
            'walk depth': tree(depth=257),
        }
        for case, malformed in cases.items():
            with self.subTest(case=case):
                self.assertFalse(self.parse(malformed)['ok'])


if __name__ == '__main__':
    unittest.main()
