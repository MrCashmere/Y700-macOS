# SPDX-License-Identifier: LicenseRef-MITNC-1.0
"""Check the merge policy with synthetic records only."""
from pathlib import Path
from contextlib import redirect_stdout
import io
import json
import tempfile
import unittest
import board_firmware as fw


class FirmwareTests(unittest.TestCase):
    def test_display_fileset(self):
        from test_video_firmware import collection
        import tm03

        drivers = tm03.BOARD/'drivers'

        def bundle(path):
            return json.loads((drivers/path).read_text())['bundle']

        panel = (bundle('soc/display/dpu/Sm8750Dpu.json'), b'__TEXT', b'Y700 UBWC VIG0/1: ready')
        gop = (bundle('soc/display/gop/NativeGopDisplay.json'), b'__TEXT', b'gop')
        lamp = bundle('board/erhai/backlight/ErhaiBacklight.json')
        self.assertEqual(lamp, 'org.erhai.driver.Backlight')
        marker = b'Y700BL: AW99706A at 76 id=%x'
        wrong = ('org.erhai.driver.ErhaiBacklight', b'__TEXT', marker)

        def verify(*entries):
            image = collection(panel, gop, *entries)
            fw.verify_display_segments(dict(tm03.segments(image, include_kernel=True)))

        verify((lamp, b'__TEXT', marker))
        for entries in ((), (wrong,), ((lamp, b'__TEXT_EXEC', marker),)):
            with self.subTest(entries=entries), self.assertRaisesRegex(ValueError, 'Backlight'):
                verify(*entries)
        with self.assertRaisesRegex(ValueError, 'missing Y700'):
            verify((lamp, b'__TEXT', b'no marker'), wrong)

    def test_display_owner(self):
        pieces = [b'Y700 UBWC VIG0/1: %s', b'gop', b'Y700BL: AW99706A at 76 id=%x']
        fw.verify_display(*pieces)
        for i in range(3):
            for tag in (b'Tianma NT36532', b'ktz8866', b'KTZ8866'):
                bad = pieces.copy()
                bad[i] += tag
                with self.assertRaises(ValueError):
                    fw.verify_display(*bad)
        for i in (0, 2):
            bad = pieces.copy()
            bad[i], bad[1] = bad[1], bad[i]
            with self.assertRaises(ValueError):
                fw.verify_display(*bad)

    def setUp(self):
        tmp = tempfile.TemporaryDirectory()
        self.addCleanup(tmp.cleanup)
        self.root = Path(tmp.name)
        self.files = self.root/'Library/Firmware/Adreno830'
        self.files.mkdir(parents=True)
        for index, (name, size) in enumerate(fw.LENGTHS.items()):
            (self.files/name).write_bytes(bytes([index])*size)
        self.board, self.up = self.root/'I', self.root/'up'
        records = fw.inventory(self.root)
        common = b'provider'+b''.join(v for k, v in records.items() if k != fw.ZAP)
        self.good = common+records[fw.ZAP]+b'end'
        self.other = common+bytes(32)+b'end'
        for variant in fw.VARIANTS:
            for folder, content in ((self.board, self.good), (self.up, self.other)):
                file = folder/variant
                file.parent.mkdir(parents=True, exist_ok=True)
                file.write_bytes(content)

    def test_pair(self):
        with self.assertRaises(ValueError):
            fw.verify(self.other, self.root)
        fw.install(self.board, self.up, self.root)
        for name in fw.VARIANTS:
            self.assertEqual((self.up/name).read_bytes(), self.good)
        fw.verify(self.good, self.root)

    def test_invalid_second_provider_leaves_first_untouched(self):
        second = self.up/fw.VARIANTS[1]
        second.write_bytes(self.other[:-1]+b'!')
        with self.assertRaises(ValueError):
            fw.install(self.board, self.up, self.root)
        self.assertEqual((self.up/fw.VARIANTS[0]).read_bytes(), self.other)

    def test_bad_project_inputs(self):
        zap = self.files/fw.ZAP
        for data in (b'', bytes(fw.LENGTHS[fw.ZAP])):
            zap.write_bytes(data)
            with self.assertRaises(ValueError):
                fw.install(self.board, self.up, self.root)


if __name__ == '__main__':
    # The fixture contains synthetic records. Do not print real-image PASS messages.
    with redirect_stdout(io.StringIO()):
        unittest.main()
