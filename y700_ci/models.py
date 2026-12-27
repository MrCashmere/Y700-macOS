# SPDX-License-Identifier: LicenseRef-MITNC-1.0
"""Public subsets of the existing ports/PowerKit build, without the local DP ABI."""
import os
from pathlib import Path
import subprocess as sp
import sys
import tempfile
import tomllib

ROOT = Path(__file__).resolve().parents[1]
sys.path[:0] = [str(ROOT), str(ROOT/"y700_turnipmetal")]


def run(*args):
    sp.run(args, check=True, cwd=ROOT)


def model(name, out):
    flags = ["-Wall", "-Wextra", "-Werror", "-O1", "-fsanitize=address,undefined", "-fno-sanitize-recover=all"]
    if name in ("tm03-board", "tm03-media", "tm03-gpu", "tm03-display"):
        import lab
        if not __debug__:
            raise RuntimeError("assertions required")
        lab.require_upstream()
        os.umask(0o077)
        os.environ.pop("Y700_TOUCH_VARIANT", None)
        os.environ.pop("Y700_TM03_PANEL_144", None)
        os.environ["Y700_TM03"] = "1"
        if name == "tm03-board":
            lab.refresh.prepare(out)
            lab.board_tests()
        elif name == "tm03-media":
            lab.media_tests(out)
        elif name == "tm03-gpu":
            lab.gpu_tests(out)
        else:
            lab.display_models(out)
    elif name in ("wifi", "ramblock-persist-system", "touch-native"):
        # Execute the receiving recipe verbatim, including any arguments to the test binary.
        tests = tomllib.loads((ROOT/"y700-macos/tests/host-tests.toml").read_text())["test"]
        target = "wifi-datapath" if name == "wifi" else name
        recipe, = [t for t in tests if t["name"] == target]
        required = ("-Werror", "-fsanitize=address,undefined", "-fno-sanitize-recover=all")
        if recipe.get("needs") or not all(flag in recipe["run"] for flag in required):
            raise ValueError("unexpected receiving test recipe: " + target)
        sp.run(["bash", "-euo", "pipefail", "-c", recipe["run"]], cwd=ROOT/"y700-macos",
               env=dict(os.environ, OUT=str(out)), check=True)
    elif name == "bluetooth":
        board = ROOT/"y700-macos"
        recipes = tomllib.loads((board/"tests/host-tests.toml").read_text())["test"]
        src = "drivers/soc/bluetooth/tests/sleep_resume_host.cpp"
        original = (board/src).read_text()
        marker = "  // Buffer 3 RX bytes in SE6 FIFO before suspend."
        assert original.count(marker) == 1
        replay = (ROOT/"y700_ci/test_bt_park.inc").read_text()
        (out/"park.cpp").write_text('#include "HciH4.h"\n' + original.replace(marker, replay + marker))
        for case in ("bluetooth-hci-shim", "bluetooth-h4-decoder-replay", "bluetooth-sleep-resume"):
            recipe, = [r["run"] for r in recipes if r["name"] == case]
            if case == "bluetooth-sleep-resume":
                assert recipe.count(src) == 1
                recipe = recipe.replace(src, '"$OUT/park.cpp"')
            assert "-fsanitize=address,undefined" in recipe and "-fno-sanitize-recover=all" in recipe
            sp.run(["bash", "-euo", "pipefail", "-c", recipe], cwd=board,
                   env=dict(os.environ, OUT=str(out)), check=True)
            print("PASS I", case)
    elif name == "camera":
        from y700_camera import stage
        stage.stage(out, calibrated=True)
        cam = out/"src/drivers/soc/camera"
        common = ROOT/"y700-macos/drivers/common"
        run(sys.executable, "-B", cam/"tests/check-readonly.py")
        run(sys.executable, "-B", "y700_camera/calibrated/test_cmio.py", out)
        run(sys.executable, "-B", "y700_camera/model.py", cam/"tests/camera_host.cpp", out/"model.h")
        for src in ("host.cpp", "calibrated/test.cpp"):
            run("clang++", "-std=c++20", *flags, "-I", cam, "-I", out, "-I", common/"include",
                "-I", common/"rpmh", "-I", out/"src/userland/camera-extension",
                ROOT/"y700_camera"/src, "-o", out/"test")
            run(out/"test")
    elif name == "menu":
        from y700_powerkit import test_usb_locale
        run("clang", "-fobjc-arc", *flags, "-framework", "Foundation",
            "y700_powerkit/test_menu.m", "-o", out/"menu")
        run(out/"menu")
        test_usb_locale.check(out/"menu")
    elif name in ("cold02", "cold03", "refresh", "panel144", "cold144"):
        from y700_powerkit import cold
        import refresh
        if name != "cold02":
            os.environ["Y700_TM03"] = "1"
        if name.endswith("144"):
            os.environ["Y700_TM03_PANEL_144"] = "1"
        if name.startswith("cold"):
            cold.test(out/"cold")
        else:
            for powerkit in ([False, True] if name == "panel144" else [True]):
                stage = out/("powerkit" if powerkit else "base")
                stage.mkdir()
                refresh.prepare(stage, powerkit=powerkit)
    else:
        raise ValueError(name)


if __name__ == "__main__":
    with tempfile.TemporaryDirectory() as tmp:
        model(sys.argv[1], Path(tmp).resolve())
