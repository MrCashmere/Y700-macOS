# SPDX-License-Identifier: LicenseRef-MITNC-1.0
"""Product-key mutations in a nested checkout. No real firmware or product build."""
from pathlib import Path
import runpy
import shutil
import subprocess as sp
import sys
import tempfile
import tomllib
import unittest

ROOT = Path(__file__).resolve().parents[1]
VENDOR = ("firmware/vendor/erhai/audio/aw88261_acf.bin", "firmware/vendor/erhai/SecParti.cfg",
          "drivers/soc/display/Sm8750Dpu/DpuScaleLut.h",
          "drivers/board/erhai/backlight/vendor/display_brightness_config_P_D.xml")


class Products(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        scratch = tempfile.TemporaryDirectory()
        cls.addClassCleanup(scratch.cleanup)
        root = Path(scratch.name).resolve()
        sp.run(["git", "init", "-q", root], check=True)
        shutil.copyfile(ROOT/".gitignore", root/".gitignore")
        cls.repo = root/"y700-macos"
        src = ROOT/"y700-macos"
        for name in sp.check_output(["git", "-C", src, "ls-files", "-z"], text=True).split("\0"):
            if name:
                path = cls.repo/name
                path.parent.mkdir(exist_ok=True, parents=True)
                shutil.copyfile(src/name, path)
        for name in VENDOR:
            (cls.repo/name).write_bytes(b"synthetic key input")
        cls.tools = cls.repo/"tools"
        cls.build = runpy.run_path(str(cls.tools/"build"))

    def mutate(self, name, data=None):
        p = self.repo/name
        if p.exists():
            old = p.read_bytes()
            self.addCleanup(p.write_bytes, old)
            p.write_bytes(old+b"\n" if data is None else data)
        else:
            self.addCleanup(p.unlink)
            p.write_bytes(data)

    def test_usb_command_header_and_scoping(self):
        path = "boards/erhai/board.toml"
        def load():
            out = self.repo.parent/"host.h"
            sp.run([sys.executable, self.repo/"drivers/soc/usb/host/board-header.py", self.repo/path, out], check=True)
            return out.read_bytes(), self.build["usb_version"](), self.build["stage0_version"]()
        header, usb, stage0 = load()
        self.mutate(path, (self.repo/path).read_bytes().replace(b"sdam_ppid = 0x071", b"sdam_ppid = 0x072"))
        changed, key, stage = load()
        self.assertNotEqual(header, changed)
        self.assertNotEqual(usb, key)
        self.assertEqual(stage0, stage)

    def test_shared_headers(self):
        for name, consumers in [
            ("drivers/common/geni/GeniSerial.h", ("keyboard", "bluetooth")),
            ("drivers/soc/bluetooth/BtRpmh.h", ("usb",)),
            ("drivers/soc/gpu/DisplayHold.h", ("backlight", "gpu")),
            ("tools/build-support/coalesce-weak.py", ("gpu",)),
            ("drivers/common/tlmm/Sm8750TlmmIrq.h", ("touch", "power")),
            ("drivers/common/tlmm/Sm8750TimedI2c.h", ("power",)),
            ("drivers/common/tlmm/Sm8750TlmmPins.h", ("power",)),
            ("drivers/soc/thermal/SchedulerCallbacks.inc", ("thermal",)),
            ("drivers/soc/thermal/ThermalServiceStart.inc", ("thermal",)),
        ]:
            before = {c: self.build[c+"_version"]() for c in consumers}
            self.mutate(name)
            for c in consumers:
                with self.subTest(name=name, group=c):
                    self.assertNotEqual(before[c], self.build[c+"_version"]())

    def test_rpmh_inputs_in_both_media_keys(self):
        def keys():
            return self.build["video_version"](), self.build["extra_version"]("camera")
        before = keys()
        self.mutate("drivers/common/include/Sm8750RpmhVote.h")
        for old, new in zip(before, keys(), strict=True):
            self.assertNotEqual(old, new)

    def test_new_include_and_non_inputs(self):
        key = self.build["keyboard_version"]
        before = key()
        self.mutate("drivers/board/erhai/keyboard/extra.inc", b"#define NEW_INPUT 1")
        self.assertNotEqual(key(), before)
        gpu = self.build["gpu_version"]
        before = gpu()
        for name in ("README.md", "extra.h.license", "tests/fixture.cpp"):
            self.mutate("drivers/soc/gpu/"+name, b"host only")
            self.assertEqual(gpu(), before)
        self.mutate("drivers/soc/gpu/active.inc", b"real source")
        self.assertNotEqual(gpu(), before)

    def test_required_vendor_files(self):
        for name in (VENDOR[0], *VENDOR[2:]):
            with self.subTest(path=name):
                key = (self.build["audio_tools"]()["version"] if name == VENDOR[0]
                       else self.build["backlight_version"])
                p = self.repo/name
                data = p.read_bytes()
                try:
                    before = key()
                    p.write_bytes(data+b"!")
                    self.assertNotEqual(before, key())
                    p.unlink()
                    with self.assertRaises(FileNotFoundError):
                        key()
                finally:
                    p.write_bytes(data)

    def test_explicit_license_and_unrelated_docs(self):
        key = self.build["extra_version"]
        before = key("camera")
        self.mutate("drivers/soc/camera/README.md", b"documentation")
        self.assertEqual(before, key("camera"))
        self.mutate("drivers/soc/camera/Sm8750Camera.json.license")
        self.assertNotEqual(before, key("camera"))
        files = runpy.run_path(str(self.tools/"installer-build"))["source_files"]()
        self.assertIn(self.repo/"drivers/soc/camera/NOTICE.md", files)

    def test_manifest_and_board_inputs(self):
        prebuilt = runpy.run_path(str(self.tools/"build-support/prebuilt.py"))
        components = prebuilt["expected_components"](self.build)
        manifest = dict(version=(self.repo/"VERSION").read_text().strip(),
                        container_image=self.build["PIN"]["container"]["image"], components=components)
        verify = prebuilt["_check_manifest_compatibility"]
        verify(manifest, self.build)
        self.mutate("pins/audio.lock.toml")
        self.mutate("boards/erhai/gop.toml")
        with self.assertRaisesRegex(ValueError, "audio.*backlight"):
            verify(manifest, self.build)
        self.assertEqual(components["drivers"]["usb"], self.build["usb_version"]())
        self.assertEqual(components["stage0"], self.build["stage0_version"]())

    def test_no_settings_and_explicit_locale(self):
        out = self.repo.parent
        profile = out/"desktop/desktop.toml"
        profile.parent.mkdir(exist_ok=True)
        digest = runpy.run_path(str(self.tools/"build-support/desktop.py"))["_recipe_volume_digests"]
        profile.write_text("[files]\n")
        initial = digest(profile)
        self.assertEqual(self.build["wifi_country"](out), "CN")
        profile.write_text("[settings]\n")
        self.assertEqual(initial, digest(profile))
        profile.write_text('[settings]\nlocale = "en_US"\n')
        self.assertEqual(self.build["wifi_country"](out), "US")
        self.assertNotEqual(initial["Data"], digest(profile)["Data"])
        self.assertEqual(initial["Project"], digest(profile)["Project"])

    def test_board_namespace(self):
        name = "boards/erhai/board.toml"
        display = self.build["backlight_version"]()
        boot = self.build["boot_board"]()
        self.mutate(name, (self.repo/name).read_bytes().replace(b"Lenovo Legion Y700 Gen 4", b"Other board"))
        self.assertNotEqual(display, self.build["backlight_version"]())
        self.assertEqual(boot, self.build["boot_board"]())

    def test_scoped_board_keys(self):
        # The upstream test clones via a .git symlink. Give its disposable fixture its own Git root.
        with tempfile.TemporaryDirectory() as scratch:
            board = Path(scratch)/"board"
            shutil.copytree(self.repo, board)
            sp.run(["git", "init", "-q", board], check=True)
            sp.run([sys.executable, "-B", "tests/build/test_build_cache.py",
                    "ScopedKeysAndInputVerificationTest.test_board_toml_scoping_for_turnip_torch_dp_camera_touch"],
                   cwd=board, check=True)

    def test_kernel_input_contract(self):
        self.assertEqual(self.build["kernel_version"](), runpy.run_path(str(ROOT/"y700_idle/prepare.py"))["E_INPUTS"])

    def test_release_namespace(self):
        usb = self.build["usb_version"]()
        self.mutate("VERSION", b"0.14.1\n")
        self.assertNotEqual(usb, self.build["usb_version"]())


if __name__ == "__main__":
    unittest.main()
