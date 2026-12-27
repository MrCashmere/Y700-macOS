# SPDX-License-Identifier: LicenseRef-MITNC-1.0
"""Offline host regressions for the Y700 desktop controls."""
from pathlib import Path
import subprocess as sp
import tempfile

import additions
import desktop

HERE = Path(__file__).resolve().parent
BOARD = HERE.parent / "y700-macos"
MENU = BOARD / "userland/menubar"
FLAGS = ["-Wall", "-Wextra", "-Werror", "-O1", "-fsanitize=address,undefined", "-fno-sanitize-recover=all"]


def torch(out, main):
    source = main.read_text()
    for name, start, end in [
        ("TorchIO.inc", "static BOOL readTorchState(", "static ErhaiStatusPrefs defaultStatusPrefs("),
        ("TorchActions.inc", "- (void)refreshTorchState {", "- (void)popoverRequestSetOrientation:"),
    ]:
        if source.count(start) != 1 or source.count(end) != 1:
            raise ValueError("unexpected menu source: " + name)
        (out / name).write_text(source.splitlines()[0] + "\n" + source[source.index(start):source.index(end)])
    sp.run(["clang", *FLAGS, "-fobjc-arc", "-fblocks", "-framework", "Foundation",
            "-I", out, HERE / "test_torch_menu.m", "-o", out / "torch"], check=True)
    sp.run([out / "torch"], check=True)


def panel_and_light(out):
    # Run the board's Hall and lamp fixtures without a sensor pack or an image.
    additions.hall(out)
    sp.run(["cc", "-std=c11", *FLAGS, "-I", out, "-I", HERE, "-I", additions.sns,
            HERE / "test_hall.c", additions.sns / "SensorsPb.c", additions.sns / "SensorsSsc.c",
            "-o", out / "hall"], check=True)
    sp.run([out / "hall"], check=True)
    additions.derived(HERE / "panel.cpp", out / "TestPanel.cpp",
                      [('#include "../y700_av/backlight.cpp"', '#include "TestBacklight.cpp"')])
    additions.derived(HERE.parent / "y700_av/backlight.cpp", out / "TestBacklight.cpp",
                      [('#include "bus.hpp"', '')])
    sp.run(["c++", "-std=c++17", *FLAGS, "-I", out, "-I", HERE,
            HERE / "test_panel.cpp", "-o", out / "panel"], check=True)
    sp.run([out / "panel"], check=True)


if __name__ == "__main__":
    with tempfile.TemporaryDirectory() as folder:
        out = Path(folder)
        sources = desktop.menu_sources(MENU, out, experimental=True, powerkit=True)
        main, = [s for s in sources if s.name == "StatusMain.m"]
        torch(out, main)
        popover, = [s for s in sources if s.name == "StatusPopoverView.m"]
        sp.run(["clang", *FLAGS, "-fobjc-arc", "-I", HERE, "-I", MENU,
                "-framework", "AppKit", "-framework", "QuartzCore", "-framework", "CoreGraphics",
                HERE / "test_popover.m", popover, "-o", out / "popover"], check=True)
        sp.run([out / "popover"], check=True)
        sp.run(["clang", "-target", "arm64-apple-macos14.0", "-Wall", "-Wextra", "-Werror",
                "-fobjc-arc", "-fblocks", "-fsyntax-only", "-DY700_MIRROR_TOUCH", "-DY700_USB_STATUS",
                "-I", HERE, "-I", MENU, *sources], check=True)
        panel_and_light(out)
