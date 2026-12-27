# SPDX-License-Identifier: LicenseRef-MITNC-1.0
"""Exercise independent cold, flip and GOP inputs in disposable trees."""
from pathlib import Path
import subprocess as sp
import sys
import tempfile
import tomllib
import unittest
from unittest.mock import patch

import board_firmware as fw
import display
import panel
import refresh
from display import ROOT

sys.path.insert(0, str(ROOT))
from y700_powerkit import cold
from y700_touch_dma import candidate


class PanelBoard(unittest.TestCase):
    def test_panel_mode_owner(self):
        source = (ROOT/"y700-macos"/display.GOP).read_text()
        common = display.adapt(source, "")
        body = display.panel(common)
        self.assertEqual(body.count('#include "ModeBlock.inc"'), 1)
        self.assertNotIn("ModeBlock.inc", common)
        self.assertNotIn("refresh_table.h", body)
        self.assertIn("uint32_t y700_active_timing(const void *);", body)
        self.assertEqual(body.count("__builtin_offsetof(NativeGopDisplay,"), 12)
        # All concurrent panel rate loads, including the copy worker, use one snapshot.
        for line in body.splitlines():
            code = line.split("//", 1)[0]
            if "fRefreshHz" in code:
                self.assertTrue(any(word in code for word in ("__atomic_", "__builtin_offsetof", "uint32_t fRefreshHz;")), code)

    def test_last_completion_wakes_after_publication(self):
        source = (ROOT/'y700-macos'/display.GOP).read_text()
        with patch.dict('os.environ', Y700_TM03='1'):
            s = display.panel(display.adapt(source, ""))
        idle = s.split('void NativeGopDisplay::reconcileIdle_gated()', 1)[1].split('\n}', 1)[0]
        ready = idle.index('if (fSubmittingSwaps == 0) {')
        wake = idle.index('if (fSwapWaitActive) thread_wakeup(', ready)
        self.assertLess(idle.index('IOLockLock(lock);'), ready)
        self.assertLess(idle.index('fSwapTimeline.reconcileIdleQueue();'), wake)
        self.assertLess(wake, idle.index('IOLockUnlock(lock);'))

    def test_rate_publication(self):
        s = refresh.panel_modes((refresh.REFRESH/"gop_refresh.cpp").read_text())
        state = [line for line in s.splitlines() if "(self, kOffRefreshHz)" in line]
        self.assertEqual(len(state), 2)
        self.assertIn("__atomic_load_n", state[0])
        self.assertIn("__ATOMIC_ACQUIRE", state[0])
        self.assertIn("__atomic_store_n", state[1])
        self.assertIn("__ATOMIC_RELEASE", state[1])
        setter = s[s.index("IOReturn y700_set_digital_out_mode("):]
        start = setter.index("if (retry) {")
        end = setter.index(state[1])
        for field in ("kOffVblDue", "kOffPeriodWindowStart", "kOffPeriodLastEdge", "kOffPeriodSteps",
                      "kOffPeriodAbs", "kOffCalibratedPeriodAbs", "kOffLastVsyncNotifyAbs"):
            self.assertIn(field, setter[start:end])
        self.assertLess(end, setter.index("ioRegSetPropNum("))

    def test_only_paired_two_link_headers(self):
        elden = display.elden
        board = elden.read("boards/elden/board.toml")
        gop = elden.read("boards/elden/gop.toml")
        for bad, other in [(board.replace(b"slices_per_link = 2", b"slices_per_link = 4"), gop),
                           (board, gop.replace(b"framebuffer-width = 1904", b"framebuffer-width = 952")),
                           *[(board.replace(b"[display.panel]\n", b"[display.panel]\nlinks = %d\n" % n), gop)
                             for n in (0, 1, 3)]]:
            self.assertNotEqual((bad, other), (board, gop))
            with self.subTest(gop=other == gop), tempfile.TemporaryDirectory() as tmp:
                out = Path(tmp).resolve()
                with patch.object(elden, "snapshot", return_value=(bad, other)), self.assertRaises(ValueError):
                    elden.panel(out)
                self.assertEqual(list(out.iterdir()), [])

    def test_touch_and_display_headers(self):
        with tempfile.TemporaryDirectory() as tmp:
            out = Path(tmp).resolve()
            display.board_header(out)
            touch = candidate.stage(out/'touch')
            irq = tomllib.loads((out/'board.toml').read_text())['touch']['irq_gpio']
            size, digest = fw.touch_pin()
            source = r'''#include <cstdio>
#include "ErhaiBoard.h"
#include "TouchBoard.h"
#include "ErhaiDpuBoard.h"
static_assert(erhai::panelReset == sm8750dpu::kPanelResetGpio);
static_assert(erhai::width == sm8750dpu::kPanelWidth && erhaitouchboard::panel_width == erhai::width);
static_assert(erhai::height == sm8750dpu::kPanelHeight && erhaitouchboard::panel_height == erhai::height);
int main() {
    std::printf("%s\n%u\n%u\n", erhai::firmwarePath, erhai::imageSize, erhai::irq);
    std::fwrite(erhai::digest, 1, sizeof(erhai::digest), stdout);
}
'''
            sp.run(['c++', '-std=c++17', '-Wall', '-Wextra', '-Werror', '-I', touch, '-I', out,
                    '-x', 'c++', '-', '-o', out/'probe'], input=source, text=True, check=True)
            self.assertEqual(sp.check_output([out/'probe']),
                             f'/Library/Firmware/{fw.TOUCH}\n{size}\n{irq}\n'.encode() + digest)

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
