# SPDX-License-Identifier: LicenseRef-MITNC-1.0
"""Exercise the video profile with synthetic files and Mach-O fileset entries."""
import hashlib
from pathlib import Path
import re
import struct
import subprocess as sp
import sys
import tempfile
import unittest
from unittest.mock import patch

import board_firmware as fw
import tm03

VIDEO = 'Sm8750Video'
DRIVER = 'org.erhai.driver.' + VIDEO
FILE = 'vpu35_4v.mbn'
MEMBER = VIDEO + '/' + FILE
NAME = 'qcom/sm8750/erhai/' + FILE
PATH = 'Library/Firmware/' + MEMBER


def collection(*entries):
    """Small LC_FILESET_ENTRY and LC_SEGMENT_64 records with absolute offsets."""
    def header(count, size):
        return struct.pack('<8I', 0xfeedfacf, 0x100000c, 2, 12, count, size, 0, 0)

    names = [(owner.encode() + b'\0').ljust((len(owner)+8) & ~7, b'\0') for owner, _, _ in entries]
    length = sum(32+len(name) for name in names)
    commands = header(len(entries), length)
    payload = b''
    for name, (_, segment, data) in zip(names, entries, strict=True):
        offset = 32 + length + len(payload)
        commands += struct.pack('<IIQQII', 0x80000035, len(name)+32, 0, offset, 32, 0) + name
        payload += header(1, 72) + struct.pack('<II16s4Q4I', 0x19, 72, segment,
                                             0, len(data), offset+104, len(data), 1, 1, 0, 0) + data
    return commands + payload


class VideoFirmware(unittest.TestCase):
    def setUp(self):
        tmp = tempfile.TemporaryDirectory()
        self.addCleanup(tmp.cleanup)
        self.board = Path(tmp.name).resolve()/'board'
        self.project = self.board.parent/'Project'
        self.file = self.project/PATH
        self.file.parent.mkdir(parents=True)
        self.payload = b'board'*1024 + b'1'
        self.file.write_bytes(self.payload)
        self.digest = hashlib.sha256(self.payload).digest()
        self.declaration = self.board/'boards/erhai/board.toml'
        self.lock = self.board/'pins/vendor-firmware.lock.toml'
        self.declaration.parent.mkdir(parents=True)
        self.lock.parent.mkdir()
        self.profile = f'[video]\nfirmware_path = "{MEMBER}"\nfirmware_name = "{NAME}"\n'
        self.record = (f'[[file]]\npath = "{MEMBER}"\nsize = {len(self.payload)}\n'
                       f'sha256 = "{self.digest.hex()}"\nimage = "vendor.img"\nmember = "/firmware/{FILE}"\n')
        self.declaration.write_text(self.profile)
        self.lock.write_text(self.record)
        self.path = ('/'+PATH).encode() + b'\0'
        self.text = (b'sm8750-video-vt=0\0sm8750-video-vt-verbose\0' + self.path +
                     b'yvv\0' + self.digest + b'\0yvv\0')
        self.entry = DRIVER, b'__TEXT', self.text

    def check(self, *entries):
        parts = dict(tm03.segments(collection(*(entries or (self.entry,)))))
        with patch.object(fw, 'I_VIDEO', (len(self.payload), self.digest)):
            fw.verify_video(parts, self.project, self.board)

    def test_owner(self):
        self.check()
        for owner, section in ((DRIVER, b'__TEXT_EXEC'), ('org.erhai.driver.other.' + VIDEO, b'__TEXT'),
                               ('org.erhai.driver.NativeGopDisplay', b'__TEXT')):
            other = owner, section, self.text
            with self.subTest(owner=owner, section=section), self.assertRaises(ValueError):
                self.check(other)
            with self.assertRaises(ValueError):
                self.check((DRIVER, b'__TEXT', self.text.replace(self.digest, b'')), other)

    def test_fileset_keys(self):
        shadow = 'org.erhai.driver.other.' + VIDEO
        parts = dict(tm03.segments(collection((shadow, b'__TEXT', self.text))))
        self.assertNotIn((VIDEO, b'__TEXT'), parts)
        with self.assertRaises(ValueError):
            dict(tm03.segments(collection(self.entry, self.entry)))

    def test_duplicate_digest_under_another_owner(self):
        with self.assertRaises(ValueError):
            self.check(self.entry, ('org.erhai.driver.Other', b'__TEXT', self.digest))

    def test_split_duplicate_owner(self):
        with self.assertRaises(ValueError):
            self.check(self.entry, (DRIVER, b'__TEXT_EXEC', b'code'))

    def test_unterminated_owner(self):
        image = bytearray(collection(self.entry))
        size, = struct.unpack_from('<I', image, 36)
        start = size - len(DRIVER)
        struct.pack_into('<I', image, 56, start)
        image[32+start:32+size] = DRIVER.encode()
        with self.assertRaises(ValueError):
            dict(tm03.segments(bytes(image)))

    def test_strings(self):
        for marker, replacement in ((self.path, b'/moved'+self.path), (self.path, self.path[:-1]+b'!'),
                                    (self.path, self.path*2), (self.path, b'/wrong/'+FILE.encode()+b'\0'),
                                    (self.digest, self.digest[:-1]), (self.digest, self.digest*2),
                                    (b'yvv\0', b'xyvv\0'), (b'yvv\0', b'yvv\0yvv\0'),
                                    (b'yvv\0', b'yvv\0sm8750-video-vt\0')):
            with self.subTest(replacement=replacement[:10]), self.assertRaises(ValueError):
                self.check((DRIVER, b'__TEXT', self.text.replace(marker, replacement, 1)))
        with self.assertRaises(ValueError):
            self.check((DRIVER, b'__TEXT', self.text[:-1]))
        with self.assertRaises(ValueError):
            self.check((DRIVER, b'__TEXT', self.text + self.path.replace(VIDEO.encode(), b'other')))
        self.check()

    def test_project(self):
        for blob in (self.payload[:-1], self.payload+b'!', self.payload[:-1]+b'0'):
            self.file.write_bytes(blob)
            with self.assertRaises(ValueError):
                self.check()
        self.file.write_bytes(self.payload)
        other = self.file.parent.parent/(VIDEO+'-elden')
        other.mkdir()
        wrong = other/FILE
        wrong.write_bytes(self.payload)
        with self.assertRaises(ValueError):
            self.check()
        self.file.unlink()
        with self.assertRaises(ValueError):
            self.check()
        retained = self.board.parent/'retained'
        wrong.rename(retained)
        self.file.symlink_to(retained)
        with self.assertRaises(ValueError):
            self.check()
        self.file.unlink()
        retained.rename(self.file)
        folder = self.file.parent
        renamed = folder.with_name(VIDEO.lower())
        folder.rename(renamed)
        with self.assertRaises(ValueError):
            self.check()
        renamed.rename(folder)
        outside = self.board.parent/'store'
        folder.rename(outside)
        folder.symlink_to(outside, target_is_directory=True)
        with self.assertRaises(ValueError):
            self.check()
        folder.unlink()
        outside.rename(folder)
        self.check()

    def test_board(self):
        for field in (MEMBER, NAME):
            self.declaration.write_text(self.profile.replace(field, field+'-other'))
            with self.assertRaises(ValueError):
                self.check()
        self.declaration.write_text(self.profile)
        for record in ('file = []', self.record*2, self.record.replace(MEMBER, MEMBER+'-other'),
                       self.record.replace(self.digest.hex(), '00'*32), self.record.replace(self.digest.hex(), '00'),
                       self.record.replace('vendor.img', 'other.img'), self.record.replace('/firmware/', '/other/'),
                       self.record.replace(str(len(self.payload)), '1')):
            self.lock.write_text(record)
            with self.assertRaises(ValueError):
                self.check()
        self.lock.write_text(self.record)
        self.check()

    def test_incomplete_lock(self):
        for line in self.record.splitlines(keepends=True)[1:]:
            self.lock.write_text(self.record.replace(line, ''))
            with self.subTest(field=line.split('=')[0]), self.assertRaises(ValueError):
                self.check()

    def test_video_variant_override(self):
        self.declaration.write_text(self.profile+'sku = "other"\n')
        with self.assertRaises(ValueError):
            self.check()

    def test_lock_variant_override(self):
        for field in ('model = "TB322FU"', 'sku = "other"', 'release = "other"'):
            self.lock.write_text(self.record+field+'\n')
            with self.subTest(field=field), self.assertRaises(ValueError):
                self.check()

    def test_lock_aliases(self):
        for alias in (self.record.replace(MEMBER, MEMBER.upper()),
                      self.record.replace(MEMBER, VIDEO+'/./'+FILE),
                      self.record.replace(MEMBER, VIDEO+'-elden/'+FILE),
                      self.record.replace(MEMBER, 'other/different.bin'),
                      self.record.replace(FILE, 'other.mbn')):
            self.lock.write_text(self.record + alias)
            with self.subTest(alias=alias), self.assertRaises(ValueError):
                self.check()

    def test_path_and_file_aliases(self):
        other = self.board.parent/'renamed'
        other.hardlink_to(self.file)
        with self.assertRaises(ValueError):
            self.check()
        other.unlink()
        for name in (self.path.upper(), b'else/'+FILE.encode()+b'\0'):
            with self.subTest(name=name), self.assertRaises(ValueError):
                self.check((DRIVER, b'__TEXT', self.text + name))

    def test_consistent_replacement_is_not_a_new_profile(self):
        new = b'x'*len(self.payload)
        digest = hashlib.sha256(new).digest()
        self.file.write_bytes(new)
        self.lock.write_text(self.record.replace(self.digest.hex(), digest.hex()))
        with self.assertRaises(ValueError):
            self.check((DRIVER, b'__TEXT', self.text.replace(self.digest, digest)))

    def test_header_consumes_checked_snapshot(self):
        size, digest = fw.video_pin(tm03.BOARD)
        for file in (self.declaration, self.lock):
            file.write_bytes((tm03.BOARD/file.relative_to(self.board)).read_bytes())
        generate = tm03.run

        def change_source(*args):
            self.declaration.write_text(self.profile.replace(NAME, "changed"))
            self.lock.write_text(self.record)
            generate(*args)

        with patch.object(tm03, 'BOARD', self.board), patch.object(tm03, 'run', change_source):
            tm03.video_header(self.board.parent)
        header = (self.board.parent/'ErhaiVideoBoard.h').read_text()
        self.assertIn(f'kFirmwareName = "{NAME}";', header)
        self.assertIn(f'kFirmwareBytes = {size};', header)
        self.assertIn(', '.join(f'0x{x:02x}' for x in digest), header)

    def test_generated_header(self):
        out = self.board.parent/'ErhaiVideoBoard.h'
        sp.run([sys.executable, '-B', tm03.VIDEO/'video-pin.py', tm03.BOARD/'boards/erhai/board.toml',
                tm03.BOARD/'pins/vendor-firmware.lock.toml', out], check=True)
        header = out.read_text()
        size, digest = fw.video_pin(tm03.BOARD)
        self.assertIn(f'kFirmwareFsPath = "/{PATH}";', header)
        self.assertIn(f'kFirmwareName = "{NAME}";', header)
        self.assertIn(f'kFirmwareBytes = {size};', header)
        raw, = re.findall(r'kFirmwareSha256\[32\] = \{([^}]+)\};', header)
        self.assertEqual(bytes(int(part, 16) for part in raw.split(',')), digest)


if __name__ == '__main__':
    unittest.main()
