# SPDX-License-Identifier: LicenseRef-MITNC-1.0
"""Offline tests with synthetic data. No firmware, devices or existing build needed."""
import argparse
import contextlib
import io
import json
from pathlib import Path
import struct
import tempfile
import unittest
from unittest import mock
import zipfile
import zlib

import fetch
import full
import pipeline
import receipt
import storage


class Workspace(unittest.TestCase):
    def setUp(self):
        scratch = tempfile.TemporaryDirectory()
        self.addCleanup(scratch.cleanup)
        self.root = Path(scratch.name)

    def test_bad_cache_is_never_trusted(self):
        blob = self.root/"sample"
        blob.write_bytes(b"bad")
        for offline in (True, False):
            with self.assertRaisesRegex(ValueError, "invalid"):
                fetch.get(blob, "https://example.invalid", "0"*64, offline)

    def test_no_incomplete_import(self):
        with mock.patch.object(pipeline, "ROOT", self.root):
            with self.assertRaisesRegex(ValueError, "BOOT.BIN"):
                pipeline.validate(self.root)
            (self.root/"inputs").mkdir()
            with self.assertRaisesRegex(ValueError, "already exists"):
                pipeline.import_files(self.root, True)

    def test_receipt_requires_fresh_validation(self):
        initial = {name: str(i) for i, name in enumerate(receipt.NAMES)}
        with mock.patch.object(receipt, "validate", return_value=initial) as check:
            receipt.record(self.root, "kc")
            self.assertEqual(receipt.reload(self.root, "kc"), ("0", "2"))
            check.return_value = dict(initial, **{"project.packed": "changed"})
            with self.assertRaisesRegex(ValueError, "changed"):
                receipt.reload(self.root, "kc")
            check.side_effect = ValueError("bad kernel")
            with self.assertRaisesRegex(ValueError, "bad kernel"):
                receipt.reload(self.root, "kc")
            self.assertEqual(check.call_count, 4)

    def test_unsupported_seed(self):
        old = struct.pack("<8sIIQQ", b"DBRDISK1", 1, 4096, storage.LOGICAL-4096, 0)
        with mock.patch.object(storage.trust_gate, "payload", return_value=(None, None, old+old, None)):
            with self.assertRaisesRegex(ValueError, "seed"):
                storage.seed(None)

    def test_matrix_does_not_claim_hardware_success(self):
        rows = storage.matrix({512: storage.MODELS[512]})
        self.assertEqual(len(rows), 6)
        self.assertEqual(sum(row["geometry"] == "stock-gpt" for row in rows), 2)
        self.assertFalse(any(row["hardware_tested"] for row in rows))
        for row in rows:
            self.assertEqual(row["macos_blocks"]+row["esp_blocks"]+row["nvram_blocks"]+
                             row["unassigned_userdata_blocks"]+storage.FIRST+5, row["lun0_blocks"])
            self.assertGreaterEqual(row["unassigned_userdata_blocks"], 16*storage.GIB)
        with self.assertRaises(ValueError):
            storage.matrix({256: storage.MODELS[1024]})
        with self.assertRaises(ValueError):
            storage.budget(storage.PAGES)

    def test_gpt_crcs_and_reciprocal_lbas(self):
        page = storage.BLOCK
        pair = []
        for primary in (True, False):
            total = storage.MODELS[256]
            buf = bytearray((6 if primary else 5)*page)
            here, other, start = (1, total-1, 2) if primary else (total-1, 1, total-5)
            off = (1 if primary else 4)*page
            struct.pack_into("<8sIIIIQQQQ16sQIII", buf, off, b"EFI PART", 65536, 92, 0, 0,
                             here, other, 6, total-6, b"a"*16, start, 32, 128,
                             zlib.crc32(bytes(page)))
            struct.pack_into("<I", buf, off+16, zlib.crc32(buf[off:off+92]))
            pair.append(storage.header(buf, primary, 32))
            for byte in (off+16, off+32, 2*page if primary else 0):
                buf[byte] ^= 1
                with self.assertRaises(ValueError):
                    storage.header(buf, primary, 32)
                buf[byte] ^= 1
        self.assertEqual(*pair)

    def test_partial_install_never_archived(self):
        out = self.root/"no.zip"
        args = argparse.Namespace(stage="pack", output=out, gpt=[], board=None, stock=None, disk=None)
        with mock.patch.object(full, "TM", self.root/"none"), contextlib.redirect_stdout(io.StringIO()):
            with self.assertRaises(SystemExit) as stop:
                full.inventory(args)
            self.assertEqual(stop.exception.code, 2)
            self.assertFalse(out.exists())

    def test_archive_whitelist_and_readback(self):
        original = self.root/"sample"
        original.write_bytes(b"a"*2048)
        (self.root/"unrelated").write_text("do not include")
        out = self.root/"result.zip"
        digest = fetch.sha(original)
        with self.assertRaisesRegex(ValueError, "readback"):
            full.archive(out, {}, {"sample": (original, "f"*64)})
        self.assertFalse(out.exists())
        with contextlib.redirect_stdout(io.StringIO()):
            full.archive(out, {}, {"sample": (original, digest)})
        with zipfile.ZipFile(out) as z:
            self.assertEqual(z.namelist(), ["manifest.json", "sample"])
            self.assertEqual(json.loads(z.read("manifest.json"))["sha256"], {"sample": digest})
        with self.assertRaisesRegex(ValueError, "new file"):
            full.archive(out, {}, {})


if __name__ == "__main__":
    unittest.main()
