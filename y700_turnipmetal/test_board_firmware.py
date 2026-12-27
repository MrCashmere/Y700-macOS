# SPDX-License-Identifier: LicenseRef-MITNC-1.0
"""Check the merge policy with synthetic records only."""
from pathlib import Path
from contextlib import redirect_stdout
import hashlib
import io
import json
import re
import struct
import tempfile
import unittest
from unittest.mock import patch
import board_firmware as fw
from y700_touch_dma import candidate


class Profile(unittest.TestCase):
    def test_gpu_rows_match_the_retained_board(self):
        header = fw.BOARD/'drivers/soc/gpu/erhai/StockFirmware.h'
        rows = re.findall(r'\{"([^"]+)", (\d+), \{([^}]+)\}\}', header.read_text())
        self.assertEqual([(name, (int(size), bytes(int(x, 0) for x in values.split(','))))
                          for name, size, values in rows], list(fw.GPU_PINS.items()))
        self.assertEqual(len(rows), 4)

    def test_unknown_board(self):
        with patch.object(fw.elden, 'manifest', return_value={'elden_inputs': {fw.elden.BOARD: '0'*64}}):
            with self.assertRaisesRegex(ValueError, 'profile'):
                fw.video_pin(fw.BOARD)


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
        self.root = Path(tmp.name).resolve()
        self.files = self.root/'Library/Firmware/Adreno830'
        self.files.mkdir(parents=True)
        pins = {}
        for index, (name, (size, _)) in enumerate(fw.GPU_PINS.items()):
            data = bytes([index])*size
            (self.files/name).write_bytes(data)
            pins[name] = size, hashlib.sha256(data).digest()
        self.enterContext(patch.object(fw, 'GPU_PINS', pins))
        self.video = self.root/'Library/Firmware'/fw.MEMBER
        self.video.parent.mkdir()
        payload = b'synthetic I video'
        self.video.write_bytes(payload)
        digest = hashlib.sha256(payload).digest()
        self.touch = self.root/'Library/Firmware/novatek/nt36536-xn242.bin'
        self.touch.parent.mkdir()
        self.touch.write_bytes(b't'*253952 + bytes(4096))
        touch_digest = hashlib.sha256(self.touch.read_bytes()).digest()
        metadata = self.root/'metadata'
        for name in ('boards/erhai/board.toml', 'pins/vendor-firmware.lock.toml'):
            (metadata/name).parent.mkdir(parents=True)
            text = (fw.BOARD/name).read_text().replace(fw.I_VIDEO[1].hex(), digest.hex())
            text = text.replace(candidate.FIRMWARE.hex(), touch_digest.hex())
            (metadata/name).write_text(text.replace(str(fw.I_VIDEO[0]), str(len(payload))))
        self.enterContext(patch.object(candidate, 'FIRMWARE', touch_digest))
        self.enterContext(patch.object(fw, 'BOARD', metadata))
        self.enterContext(patch.object(fw, 'I_VIDEO', (len(payload), digest)))
        self.board, self.up = self.root/'I', self.root/'up'
        records = fw.inventory(self.root)
        common = b'provider'+b''.join(v for k, v in records.items() if k != fw.ZAP)
        self.good = common+records[fw.ZAP]+b'end'
        _, original = fw.vendor_pin(fw.BOARD, fw.ADRENO+'/'+fw.ZAP)
        self.other = common+original+b'end'
        for variant in fw.VARIANTS:
            for folder, content in ((self.board, self.good), (self.up, self.other)):
                file = folder/variant
                file.parent.mkdir(parents=True, exist_ok=True)
                file.write_bytes(content)

    def link_records(self):
        # Different arm64e records carry the same three common digests.
        common = list(fw.GPU_PINS.values())[:3]
        rules = b''.join(struct.pack('<QQ32sI4x', 0, size, digest, skip)
                         for (size, digest), skip in zip(common, (0, 4, 4)))
        provider = b''.join(struct.pack('<QI32s4x', 0, size, digest)
                            for size, digest in fw.GPU_PINS.values())
        return rules, provider

    def test_distinct_linked_tables(self):
        rules, provider = self.link_records()
        self.linked(rules + provider)
        for malformed in (rules, provider, provider*2, rules*2 + provider, rules + provider*2,
                          rules + provider[48:96] + provider[:48] + provider[96:],
                          rules[:48] + bytes([1]) + rules[49:] + provider,
                          rules + provider[:8] + bytes(4) + provider[12:]):
            with self.subTest(size=len(malformed)), self.assertRaises(ValueError):
                self.linked(malformed)

    def linked(self, data, *, owner=None, section=b'__DATA_CONST'):
        import tm03
        from test_video_firmware import collection
        video = b'/Library/Firmware/'+fw.MEMBER.encode()+b'\0yvv\0'+fw.I_VIDEO[1]+b'\0yvv\0'
        kc = collection((owner or 'org.erhai.driver.'+fw.GPU, section, data),
                        ('org.erhai.driver.'+fw.VIDEO, b'__TEXT', video))
        fw.verify(kc, self.root, dict(tm03.segments(kc)))

    def test_pair(self):
        with self.assertRaises(ValueError):
            self.linked(self.other)
        fw.install(self.board, self.up, self.root)
        for name in fw.VARIANTS:
            self.assertEqual((self.up/name).read_bytes(), self.good)
        self.linked(b"".join(self.link_records()))

    def test_video_and_gpu_must_belong_to_the_same_project(self):
        self.video.rename(self.video.with_name('other.mbn'))
        with self.assertRaises(ValueError):
            self.linked(b"".join(self.link_records()))
        with self.assertRaises(ValueError):
            fw.install(self.board, self.up, self.root)
        for variant in fw.VARIANTS:
            self.assertEqual((self.up/variant).read_bytes(), self.other)

    def test_touch_must_match_the_driver_before_install_and_on_readback(self):
        lock = fw.BOARD/'pins/vendor-firmware.lock.toml'
        original = lock.read_text()
        changed = b'x' + self.touch.read_bytes()[1:]
        self.touch.write_bytes(changed)
        for metadata in (original, original.replace(candidate.FIRMWARE.hex(), hashlib.sha256(changed).hexdigest())):
            lock.write_text(metadata)
            with self.subTest(lock_changed=metadata != original):
                with self.assertRaises(ValueError):
                    self.linked(b"".join(self.link_records()))
                with self.assertRaises(ValueError):
                    fw.install(self.board, self.up, self.root)
                for variant in fw.VARIANTS:
                    self.assertEqual((self.up/variant).read_bytes(), self.other)

    def test_touch_identity(self):
        lock = fw.BOARD/'pins/vendor-firmware.lock.toml'
        original = lock.read_text()
        for old, new in (('novatek/', 'other/'), ('dtbo.img', 'vendor.img'), ('258048', '253952'),
                         ('firmware-data-0', 'firmware-data-1'), ('nt36536-xn242.bin"', 'nt36536-xn242.bin"\nsku = "other"')):
            with self.subTest(field=old), self.assertRaises(ValueError):
                lock.write_text(original.replace(old, new))
                fw.inventory(self.root)
        lock.write_text(original + '\n[[file]]\npath = "other.bin"\nmember = "nt36536@0/firmware-data-0"\n')
        with self.assertRaises(ValueError):
            fw.inventory(self.root)
        lock.write_text(original)
        alias = self.root/self.touch.name.upper()
        alias.write_bytes(self.touch.read_bytes())
        with self.assertRaises(ValueError):
            fw.inventory(self.root)
        alias.unlink()
        alias.hardlink_to(self.touch)
        with self.assertRaises(ValueError):
            fw.inventory(self.root)

    def test_invalid_second_provider_leaves_first_untouched(self):
        second = self.up/fw.VARIANTS[1]
        second.write_bytes(self.other[:-1]+b'!')
        with self.assertRaises(ValueError):
            fw.install(self.board, self.up, self.root)
        self.assertEqual((self.up/fw.VARIANTS[0]).read_bytes(), self.other)

    def test_same_size_replacement_in_both_providers(self):
        # Replacing the Project and both I records together used to pass.
        zap = self.files/fw.ZAP
        old = hashlib.sha256(zap.read_bytes()).digest()
        zap.write_bytes(b'x'*fw.GPU_PINS[fw.ZAP][0])
        changed = hashlib.sha256(zap.read_bytes()).digest()
        for variant in fw.VARIANTS:
            (self.board/variant).write_bytes(self.good.replace(old, changed))
        with self.assertRaises(ValueError):
            fw.install(self.board, self.up, self.root)
        for variant in fw.VARIANTS:
            self.assertEqual((self.up/variant).read_bytes(), self.other)

    def test_project_aliases(self):
        zap = self.files/fw.ZAP
        alias = self.root/fw.ZAP.upper()
        alias.write_bytes(zap.read_bytes())
        with self.assertRaises(ValueError):
            fw.inventory(self.root)
        alias.unlink()
        alias = self.root/'second-name'
        alias.hardlink_to(zap)
        with self.assertRaises(ValueError):
            fw.inventory(self.root)
        alias.unlink()
        folder = self.root/'moved'
        self.files.rename(folder)
        self.files.symlink_to(folder, target_is_directory=True)
        with self.assertRaises(ValueError):
            fw.inventory(self.root)

    def test_provider_aliases(self):
        a, b = (self.board/name for name in fw.VARIANTS)
        b.unlink()
        b.hardlink_to(a)
        with self.assertRaises(ValueError):
            fw.install(self.board, self.up, self.root)
        self.assertEqual((self.up/fw.VARIANTS[0]).read_bytes(), self.other)

    def test_reject_duplicate_provider(self):
        shadow = self.up/'other'/fw.VARIANTS[0]
        shadow.parent.mkdir()
        shadow.write_bytes(self.other)
        with self.assertRaises(ValueError):
            fw.install(self.board, self.up, self.root)
        self.assertEqual((self.up/fw.VARIANTS[0]).read_bytes(), self.other)

    def test_release_zap_record(self):
        (self.up/fw.VARIANTS[1]).write_bytes(self.good)
        with self.assertRaises(ValueError):
            fw.install(self.board, self.up, self.root)
        self.assertEqual((self.up/fw.VARIANTS[0]).read_bytes(), self.other)

    def test_linked_owner(self):
        owner = 'org.erhai.driver.'+fw.GPU
        control = b"".join(self.link_records())
        _, release = fw.vendor_pin(fw.BOARD, fw.ADRENO+'/'+fw.ZAP)
        for module, section, data in ((owner, b'__TEXT_EXEC', control),
                                      (owner, b'__DATA_CONST', control+release),
                                      ('org.erhai.driver.other.'+fw.GPU, b'__DATA_CONST', control),
                                      (owner, b'__DATA_CONST', control*2)):
            with self.subTest(module=module, section=section), self.assertRaises(ValueError):
                self.linked(data, owner=module, section=section)

    def test_bad_project_inputs(self):
        zap = self.files/fw.ZAP
        for data in (b'', bytes(fw.GPU_PINS[fw.ZAP][0])):
            zap.write_bytes(data)
            with self.assertRaises(ValueError):
                fw.install(self.board, self.up, self.root)


if __name__ == '__main__':
    # The fixture contains synthetic records. Do not print real-image PASS messages.
    with redirect_stdout(io.StringIO()):
        unittest.main()
