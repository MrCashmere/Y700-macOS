# SPDX-License-Identifier: LicenseRef-MITNC-1.0
"""Exercise independent cold, flip and GOP inputs in disposable trees."""
from pathlib import Path
import sys
import tempfile
import unittest

import panel
from display import ROOT

sys.path.insert(0, str(ROOT))
from y700_powerkit import cold


class PanelBoard(unittest.TestCase):
    def test_stages(self):
        with tempfile.TemporaryDirectory() as tmp:
            base = Path(tmp).resolve()
            sleep, flip, gop = base/"cold", base/"flip", base/"gop"
            cold.prepare(sleep)
            panel.prepare(flip, ROOT.parent/"turnip-upstream-015")
            name = "ErhaiDpuBoard.h"
            expected = (sleep/name).read_bytes()
            self.assertEqual((flip/name).read_bytes(), expected)
            gop.mkdir()
            panel.board_header(gop)
            self.assertEqual((gop/name).read_bytes(), expected)
            panel.check_headers(flip, gop, sleep)
            for stage in (sleep, flip, gop):
                with self.subTest(stage=stage.name):
                    (stage/name).write_bytes(expected.replace(b"kSliceWidth = 476u", b"kSliceWidth = 848u"))
                    with self.assertRaises(ValueError):
                        panel.check_headers(flip, gop, sleep)
                    (stage/name).write_bytes(expected)
            sleep.rename(base/"missing-cold")
            with self.assertRaises(FileNotFoundError):
                panel.check_headers(flip, gop, sleep)
            (gop/name).unlink()
            with self.assertRaises(FileNotFoundError):
                panel.check_headers(flip, gop)


if __name__ == "__main__":
    unittest.main()
