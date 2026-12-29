# SPDX-License-Identifier: LicenseRef-MITNC-1.0
"""Negative cases for the independent public plan and changed test inventory."""
import copy
import os
from pathlib import Path
import tempfile
import tomllib
import unittest
from unittest.mock import patch

import run


class Inventory(unittest.TestCase):
    def setUp(self):
        self.suites = tomllib.loads((run.ROOT/"y700_ci/suites.toml").read_text())

    def test_cannot_shrink_or_replace_the_published_plan(self):
        for edit in (lambda s: s["upstream"].pop(), lambda s: s["groups"]["ports"].pop("wifi"),
                     lambda s: s["groups"]["ports"].update(wifi="echo pass")):
            with self.subTest(edit=edit), self.assertRaises(ValueError):
                changed = copy.deepcopy(self.suites)
                edit(changed)
                run.plan(changed)

    def test_a_zero_exit_does_not_hide_a_skip(self):
        with tempfile.TemporaryDirectory() as tmp:
            root = Path(tmp)
            for i, line in enumerate(("  SKIP unavailable", "OK (skipped=1)", "1 passed, 0 failed, 1 skipped")):
                row = run.exercise("integrated", root, root, os.environ, root/str(i), script=f"echo '{line}'")
                self.assertFalse(run.passed(row), line)

    def test_registration_is_by_path(self):
        import inventory
        path = "board/tests/clock.cpp"
        for program in ("int main() {}", "int\nmain(void) {}", "int main(int argc, char **argv) {}"):
            with self.assertRaisesRegex(ValueError, "clock.cpp"):
                inventory.check_files({path: program}, {}, {"unit.other": ["other/tests/clock.cpp"]})
        inventory.check_files({path: "int main() {}"}, {}, {"unit.clock": [path]})
        inventory.check_files({path: "int helper() {}"}, {}, {})
        with self.assertRaisesRegex(ValueError, "deleted"):
            inventory.check_files({path: None}, {path: "int main() {}"}, {})
        with self.assertRaisesRegex(ValueError, "assertion"):
            inventory.check_files({path: "int main() {}"}, {path: "int main() { CHECK(call()); }"},
                                  {"unit.clock": [path]})

    def test_changes_are_unioned_without_filtering_the_full_plan(self):
        import inventory
        names, _ = run.plan(self.suites)
        affected = inventory.touched(names, {"ports.wifi": ["radio/"], "tm03.gpu": ["doc.md"]},
                                     ["radio/README.md", "radio/test.license", "doc.md", "doc.md"])
        self.assertEqual(affected, ["tm03.gpu"])
        self.assertEqual(inventory.touched(names, {"ports.wifi": ["radio/"]}, ["radio/a", "radio/b"]),
                         ["ports.wifi"])
        self.assertIn("tm03.media", names)

    def test_linux_volume_source_selects_the_menu_suite(self):
        import inventory
        names, _ = run.plan(self.suites)
        jobs = inventory.touched(names, self.suites["inputs"], ["y700-macos/tools/installer/layout.py"])
        self.assertIn("gates.boot-menu", jobs)

    def test_comparison_cannot_replace_the_board_pin(self):
        import comparison
        with tempfile.TemporaryDirectory() as folder:
            target = Path(folder)
            with self.assertRaisesRegex(ValueError, 'build pin'):
                comparison.prepare(target, "0"*40)
            for source, message in [("relative", "local Git checkout"), (str(run.ROOT), "comparison HEAD")]:
                with self.subTest(source=source), patch.dict(os.environ, Y700_COMPARISON_SOURCE=source):
                    with self.assertRaisesRegex(ValueError, message):
                        comparison.prepare(target, run.baseline()["upstream"])
            self.assertEqual(list(target.iterdir()), [])

    def test_tm100_lanes_and_local_inputs(self):
        import tm100
        for lane in tm100.LANES:
            changed = copy.deepcopy(self.suites)
            changed["groups"]["tm100"][lane] = "echo pass"
            with self.subTest(lane=lane), self.assertRaisesRegex(ValueError, "TM100"):
                run.plan(changed)
        with tempfile.TemporaryDirectory() as folder:
            for src in ("relative", str(Path(folder)/"missing")):
                with patch.dict(os.environ, Y700_TM100_SYSTEM=src), self.assertRaisesRegex(ValueError, "SYSTEM"):
                    tm100.prepare(Path(folder))
                self.assertEqual(list(Path(folder).iterdir()), [])

    def test_working_tree(self):
        import inventory
        result = inventory.audit(run.ROOT, self.suites, inventory.BASE)
        self.assertIn("gates.inventory", result["touched"])
        self.assertEqual(result["owners"]["y700_ci/test_inventory.py"], ["gates.inventory"])


if __name__ == "__main__":
    unittest.main()
