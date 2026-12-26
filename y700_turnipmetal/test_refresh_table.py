# SPDX-License-Identifier: BSD-2-Clause-Patent
"""Independent mode records for the board, GOP and DPU binary contracts."""
import os
import struct
import unittest
from unittest.mock import patch

import lab
import refresh


def pack(*records):
    return b"".join(struct.pack("<6I", *row) for row in records)


CONTROL = pack((120,1000,1000,26,330,138), (60,1001,990,3426,330,138),
               (90,1002,995,26,50,330), (165,1003,998,26,50,50))
OLD = CONTROL + pack((144,1004,997,481,50,50))
PANEL = pack((120,1000,1005,26,330,138), (165,1001,1004,26,50,50),
             (144,1002,1003,481,50,50), (90,1003,1002,26,50,330), (60,1004,1001,3426,330,138))


class TableTests(unittest.TestCase):
    def test_profiles(self):
        for candidate, table in ((False, CONTROL), (True, PANEL)):
            with patch.dict(os.environ, Y700_TM03="1", Y700_TM03_PANEL_144="1" if candidate else ""):
                for module in ("NativeGopDisplay", "Sm8750Dpu"):
                    refresh.verify_table(b"source"+table+b"end", module)
                    other = CONTROL if candidate else PANEL
                    more = pack((75,1000+len(table)//24,980,26,50,50))
                    for bad in (b"", OLD, other, table[:-1], table+table, table+more, more+table,
                                table+other, other+table, table+OLD, OLD+table):
                        with self.subTest(candidate=candidate, module=module, size=len(bad)), self.assertRaises(ValueError):
                            refresh.verify_table(bad, module)
                    for field in range(0, len(table), 4):
                        bad = bytearray(table)
                        bad[field] ^= 1
                        with self.subTest(field=field), self.assertRaises(ValueError):
                            refresh.verify_table(bytes(bad), module)

    def test_extra_ids(self):
        for candidate, table in ((False, CONTROL), (True, PANEL)):
            with patch.dict(os.environ, Y700_TM03="1", Y700_TM03_PANEL_144="1" if candidate else ""):
                for hz in (0, 24, 241, 0xffffffff):
                    extra = pack((hz,1000+len(table)//24,1000,26,50,50))
                    for bad in (table+extra, extra+table, pack((hz,999,998,26,50,50))+table):
                        with self.subTest(candidate=candidate, hz=hz), self.assertRaises(ValueError):
                            refresh.verify_table(bad, "extended")

    def test_linked_pair(self):
        for candidate, table, other in ((False, CONTROL, PANEL), (True, PANEL, CONTROL)):
            with patch.dict(os.environ, Y700_TM03="1", Y700_TM03_PANEL_144="1" if candidate else ""):
                parts = {(m, b"__TEXT"): (0, table) for m in ("NativeGopDisplay", "Sm8750Dpu")}
                lab.check_panel_tables(parts)
                for key in parts:
                    for bad in (other, OLD, b"", table+other):
                        with self.subTest(module=key[0], candidate=candidate), self.assertRaises(ValueError):
                            lab.check_panel_tables(parts | {key: (0, bad)})
                    with self.assertRaises(KeyError):
                        lab.check_panel_tables({k: v for k, v in parts.items() if k != key})

    def test_control_without_donor(self):
        with patch.dict(os.environ, Y700_TM03_PANEL_144="", Y700_ELDEN_SOURCE="/missing"):
            refresh.verify_table(CONTROL, "control")
            for tail in (struct.pack("<I", 144), struct.pack("<II", 0, 1004)):
                with self.assertRaises(ValueError):
                    refresh.verify_table(CONTROL+tail, "control")


if __name__ == "__main__":
    unittest.main()
