# SPDX-License-Identifier: BSD-2-Clause-Patent
"""Check the user-visible strings requested by ErhaiStatus in both languages."""
from pathlib import Path
import re
import unittest

MENU = Path(__file__).resolve().parents[1]


class LocalizationTest(unittest.TestCase):
    def test_literal_lookups(self):
        keys = {key for source in MENU.glob('*.m')
                for key in re.findall(r'\bL(?:Pop)?\(@"([^"]+)"\)', source.read_text())}
        self.assertTrue(keys)
        for locale in ('en', 'zh-Hans'):
            table = MENU / f'{locale}.lproj/Localizable.strings'
            entries = re.findall(r'^"([^"]+)"\s*=\s*"(.+)";$', table.read_text(), re.MULTILINE)
            translations = dict(entries)
            with self.subTest(locale=locale):
                self.assertEqual(len(entries), len(translations), 'duplicate localization key')
                self.assertEqual(keys - translations.keys(), set())

    def test_mirror_touch_profiles(self):
        for locale in ('en', 'zh-Hans'):
            table = MENU / f'{locale}.lproj/Localizable.strings'
            labels = dict(re.findall(r'^"admin\.mirrorTouch\.(\w+)"\s*=\s*"(.+)";$', table.read_text(), re.MULTILINE))
            with self.subTest(locale=locale):
                self.assertEqual(set(labels), {'title', 'axes', 'native', 'forward', 'reverse', 'auto',
                                               'crop', 'fit', 'full'})
                self.assertEqual(len(set(labels.values())), len(labels))
                for angle in (0, 90, 180, 270):
                    self.assertIn(f'{angle}°', labels['title'] % angle)

    def test_global_keyboard_pointer_label(self):
        for locale, label in [('en', 'Keyboard pointer conversion'), ('zh-Hans', '屏幕键盘指针转换')]:
            table = MENU / f'{locale}.lproj/Localizable.strings'
            with self.subTest(locale=locale):
                self.assertIn(f'"admin.keyboardPointer" = "{label}";', table.read_text().splitlines())


if __name__ == '__main__':
    unittest.main()
