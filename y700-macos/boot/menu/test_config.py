#!/usr/bin/env python3
# SPDX-License-Identifier: BSD-2-Clause-Patent
"""Host unit tests for boot/menu unixnu.toml generation and updates."""
from pathlib import Path
import sys
import tempfile
import tomllib
import unittest

REPO = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(REPO))

from boot.menu import (  # noqa: E402
    DEFAULT_FALLBACK_TIMEOUT,
    DEFAULT_MULTI_TIMEOUT,
    LAYOUTS,
    LinuxEntry,
    MacosEntry,
    generate_unixnu_toml,
    parse_unixnu_toml,
    set_default_system,
)
from boot.menu.config import main as cli_main  # noqa: E402


class MenuConfigTests(unittest.TestCase):
    def test_single_os_hides_menu_by_default(self):
        text = generate_unixnu_toml(LAYOUTS["macos"])
        doc = tomllib.loads(text)
        self.assertEqual(doc["version"], 1)
        self.assertEqual(doc["boot"]["default"], "macos")
        self.assertEqual(doc["boot"]["timeout"], 0)
        self.assertEqual(doc["boot"]["fallback_timeout"], DEFAULT_FALLBACK_TIMEOUT)
        self.assertEqual(doc["ui"]["title"], "Lenovo Legion Y700 Gen 4")
        ids = [e["id"] for e in doc["entry"]]
        self.assertEqual(ids, ["macos", "reset", "shutdown", "fastboot"])
        mac = doc["entry"][0]
        self.assertEqual(mac["type"], "xnu")
        self.assertEqual(mac["path"], "/EFI/DARWIN/BOOT.BIN")

    def test_title_uses_the_nested_product_table(self):
        with tempfile.TemporaryDirectory() as tmp:
            board = Path(tmp) / "title.toml"
            board.write_text('  [other]\nproduct-name = "Other"\n'
                             '\t[adt.product.string]\nproduct-name = "OnePlus Pad 2 Pro"\n')
            doc = tomllib.loads(generate_unixnu_toml(LAYOUTS["macos"], board_config=board))
            self.assertEqual(doc["ui"]["title"], "OnePlus Pad 2 Pro")

    def test_only_direct_entries_are_listed(self):
        text = (
            'version = 1\n# id = "installer"\nnotes = """\n[[entry]]\nid = "installer"\n"""\n'
            '  [boot]\ndefault = "android"\ntimeout = -1\nfallback_timeout = 20\n'
            '\t[boot.options]\ndefault = "linux"\n  [ui]\ntitle = "Custom"\n'
            '  [[entry]]\nid = "macos"\n\t[entry.options]\nid = "installer"\n'
            '  [[entry.items]]\nid = "linux"\n\t[[vendor.entry]]\nid = "installer"\n'
            '\t[[entry]]\nid = "android"\n  [[entry]]\nid = "linux"\nenabled = false\n'
        )
        parsed = parse_unixnu_toml(text)
        self.assertEqual(parsed["systems"], ("macos", "android"))
        self.assertEqual((parsed["default"], parsed["timeout"], parsed["fallback_timeout"], parsed["title"]),
                         ("android", -1, 20, "Custom"))
        self.assertEqual([e["id"] for e in parsed["entries"]], ["macos", "android", "linux"])
        self.assertEqual(parsed["entries"][0]["options"], {"id": "installer"})
        self.assertEqual(parsed["entries"][0]["items"], [{"id": "linux"}])

    def test_indented_installer_entries_keep_their_order_and_paths(self):
        for key in ('id="installer"', "id = 'installer'", 'id\t=\t"installer"', '"id" = "inst\\u0061ller"'):
            with self.subTest(key=key):
                text = ('version = 1\n[[entry]]\nid = "macos"\n\t[[entry]] # custom\n' + key +
                        '\npath = "/custom"\n')
                parsed = parse_unixnu_toml(text)
                self.assertEqual(parsed["systems"], ("macos",))
                self.assertEqual((parsed["default"], parsed["title"]), ("macos", "UniXNU"))
                entries = [{"id": "macos"}, {"id": "installer", "path": "/custom"}]
                self.assertEqual(parsed["entries"], entries)
                history = text + '  [[entry]]\nid = "installer"\npath = "/other"'
                self.assertEqual(parse_unixnu_toml(history)["entries"], entries + [{"id": "installer", "path": "/other"}])

    def test_wrong_table_shapes_are_not_defaults(self):
        for name in ("boot", "ui"):
            for value in (f"{name} = false", f"{name} = 0", f" \t[[{name}]]"):
                with self.subTest(value=value), self.assertRaisesRegex(ValueError, rf"\[{name}\]"):
                    parse_unixnu_toml(f'version = 1\n{value}\n[[entry]]\nid = "macos"\n')
        for value in ('  [entry]\nid = "macos"', '\t[[entry.items]]\nid = "macos"',
                      'entry = ["macos"]', 'entry = [{id = "macos"}, 1]'):
            with self.subTest(value=value), self.assertRaisesRegex(ValueError, r"\[\[entry\]\]"):
                parse_unixnu_toml(f"version = 1\n{value}\n")

    def test_only_boot_default_changes(self):
        for newline in ('\n', '\r\n'):
            for header in ('[boot]', '  [ boot ]  # main', '\t[boot]'):
                with self.subTest(newline=newline, header=header):
                    text = newline.join([
                        'version = 1', 'note = """', "default = '", '"""',
                        '  [neighbor]', 'default = "keep"', header,
                        ' default \t= "macos" \t# keep this quote \'',
                        '\t[boot.other]', 'default = "also keep"',
                        ' [[entry]]', 'id = "macos"', '  [[entry]]', 'id = "android"',
                    ])
                    changed = text.replace('= "macos" \t#', '= "android" \t#')
                    self.assertEqual(set_default_system(text, 'macos'), text)
                    self.assertEqual(set_default_system(text, 'android'), changed)
                    self.assertEqual(set_default_system(changed, 'macos'), text)
                    self.assertEqual(set_default_system(changed, 'android'), changed)

    def test_multiline_string_cannot_supply_or_hide_an_assignment(self):
        entries = '\n  [[entry]]\nid = "macos"\n  [[entry]]\nid = "android"\n'
        for quote in ("'", '"'):
            prefix = 'version = 1\nnotes = """\n\t[boot]\ndefault = ' + quote + '\n"""\n'
            for newline in ('\n', '\r\n'):
                with self.subTest(newline=newline, quote=quote):
                    hidden = prefix + '  [boot]\n\tdefault = "macos" # ' + quote + entries
                    hidden = hidden.replace('\n', newline)
                    expected = hidden.replace('= "macos" #', '= "android" #')
                    self.assertEqual(set_default_system(hidden, 'android'), expected)
                    self.assertEqual(tomllib.loads(expected)['notes'], tomllib.loads(hidden)['notes'])
        for section in ('[other]', '  [boot.nested]', '\t[ui]'):
            source = 'version = 1\n' + section + '\ndefault = "android"' + entries
            with self.subTest(section=section), self.assertRaisesRegex(ValueError, r'\[boot\] default'):
                set_default_system(source, 'macos')
        off = 'version = 1\n\t[boot]\ndefault = "macos"' + entries + 'enabled = false\n'
        with self.assertRaisesRegex(ValueError, 'not installed'):
            set_default_system(off, 'android')
        with self.assertRaisesRegex(ValueError, 'not an installed'):
            set_default_system(off.replace('default = "macos"', 'default = "android"'), 'macos')

    def test_all_four_installer_layouts(self):
        expected = {
            "macos": (["macos", "reset", "shutdown", "fastboot"], 0, False),
            "android-macos": (["macos", "android", "reset", "shutdown", "fastboot"], DEFAULT_MULTI_TIMEOUT, False),
            "linux-macos": (["macos", "linux", "reset", "shutdown", "fastboot"], DEFAULT_MULTI_TIMEOUT, True),
            "android-linux-macos": (
                ["macos", "linux", "android", "reset", "shutdown", "fastboot"],
                DEFAULT_MULTI_TIMEOUT,
                True,
            ),
        }
        for layout_name, (want_ids, want_timeout, has_linux) in expected.items():
            text = generate_unixnu_toml(LAYOUTS[layout_name])
            doc = tomllib.loads(text)
            self.assertEqual([e["id"] for e in doc["entry"]], want_ids)
            self.assertEqual(doc["boot"]["timeout"], want_timeout)
            self.assertEqual(doc["boot"]["default"], "macos")
            if has_linux:
                self.assertEqual(doc["driver"], [{"path": "/EFI/UniXNU/Ext4Dxe.efi", "connect": True}])
                linux = next(e for e in doc["entry"] if e["id"] == "linux")
                self.assertEqual(linux["volume"], "linux_rootfs")
                self.assertEqual(linux["path"], "/boot/erhai/vmlinuz")
                self.assertEqual(linux["initrd"], "/boot/erhai/initrd.img")
                self.assertEqual(linux["dtb"], "/boot/erhai/dtb")
                self.assertEqual(linux["args_file"], "/boot/erhai/cmdline")
            else:
                self.assertNotIn("driver", doc)

    def test_multi_os_mac_style_zero_timeout_and_android_action(self):
        text = generate_unixnu_toml(
            ("android", "macos", "linux"),
            default="linux",
            timeout=0,
            linux=LinuxEntry(
                title="Ubuntu 24.04",
                path="/EFI/LINUX/Image",
                initrd="/EFI/LINUX/initrd.img",
                dtb="/EFI/LINUX/sm8750-erhai.dtb",
                args="root=PARTLABEL=linux_rootfs rw quiet",
            ),
        )
        parsed = parse_unixnu_toml(text)
        self.assertEqual(parsed["systems"], ("macos", "linux", "android"))
        self.assertEqual(parsed["default"], "linux")
        self.assertEqual(parsed["timeout"], 0)
        by_id = {e["id"]: e for e in parsed["entries"]}
        self.assertEqual(by_id["android"], {
            "id": "android",
            "title": "Android",
            "type": "action",
            "action": "android",
        })
        self.assertEqual(by_id["linux"]["args"], "root=PARTLABEL=linux_rootfs rw quiet")
        self.assertEqual(by_id["linux"]["dtb"], "/EFI/LINUX/sm8750-erhai.dtb")

    def test_set_default_preserves_comments_drivers_and_custom_fields(self):
        initial = (
            generate_unixnu_toml(
                LAYOUTS["android-linux-macos"],
                macos=MacosEntry(path="/EFI/DARWIN/BOOT.BIN", args="-v"),
                linux=LinuxEntry(args="console=tty0"),
            )
            + "# operator note preserved across default switches\n"
        )
        initial = initial.replace('default = "macos"', 'default = "macos" # initial default', 1)
        updated = set_default_system(initial, "android")
        self.assertIn("# operator note preserved across default switches\n", updated)
        self.assertIn('default = "android" # initial default', updated)
        parsed = parse_unixnu_toml(updated)
        self.assertEqual(parsed["default"], "android")
        self.assertEqual(parsed["timeout"], DEFAULT_MULTI_TIMEOUT)
        doc = tomllib.loads(updated)
        self.assertEqual(doc["driver"], [{"path": "/EFI/UniXNU/Ext4Dxe.efi", "connect": True}])
        by_id = {e["id"]: e for e in parsed["entries"]}
        self.assertEqual(by_id["macos"]["args"], "-v")
        self.assertEqual(by_id["linux"]["args"], "console=tty0")

        macos_only = generate_unixnu_toml(LAYOUTS["macos"])
        with self.assertRaises(ValueError):
            set_default_system(macos_only, "linux")
        with self.assertRaises(ValueError):
            set_default_system(macos_only, "fastboot")

    def test_validation_errors(self):
        with self.assertRaises(ValueError):
            generate_unixnu_toml(())
        with self.assertRaises(ValueError):
            generate_unixnu_toml(("windows",))
        with self.assertRaises(ValueError):
            generate_unixnu_toml(("macos", "macos"))
        with self.assertRaises(ValueError):
            generate_unixnu_toml(("macos",), default="android")
        with self.assertRaises(ValueError):
            generate_unixnu_toml(("macos",), macos=MacosEntry(path="relative/BOOT.BIN"))
        with self.assertRaises(ValueError):
            generate_unixnu_toml(("linux",), linux=LinuxEntry(dtb="firmware"))
        with self.assertRaises(ValueError):
            generate_unixnu_toml(("macos",), timeout=-2)
        with self.assertRaises(ValueError):
            generate_unixnu_toml(("macos",), fallback_timeout=0)

        custom_fb = parse_unixnu_toml(generate_unixnu_toml(("macos",), fallback_timeout=20))
        self.assertEqual(custom_fb["fallback_timeout"], 20)

    def test_cli_roundtrip(self):
        with tempfile.TemporaryDirectory() as tmp:
            cfg = Path(tmp) / "unixnu.toml"
            self.assertEqual(cli_main(["generate", "--layout", "android-macos", "-o", str(cfg)]), 0)
            self.assertEqual(parse_unixnu_toml(cfg.read_text())["default"], "macos")
            self.assertEqual(cli_main(["default", str(cfg), "android"]), 0)
            self.assertEqual(parse_unixnu_toml(cfg.read_text())["default"], "android")


if __name__ == "__main__":
    unittest.main()
