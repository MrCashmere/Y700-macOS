# SPDX-License-Identifier: LicenseRef-MITNC-1.0
"""Offline tests with synthetic data. No firmware, devices or existing build needed."""
import argparse
import contextlib
import hashlib
import io
import json
import os
from pathlib import Path
import struct
import subprocess as sp
import sys
import tempfile
import unittest
from unittest import mock
import zipfile
import zlib

import bootstrap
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

    def test_xz_before_toolchain(self):
        # A tar without XZ support must stop before any other toolchain extraction.
        with mock.patch.object(bootstrap, "ROOT", self.root), mock.patch.object(bootstrap, "CACHE", self.root), \
                mock.patch.object(bootstrap, "I", self.root/"i"), \
                mock.patch.object(bootstrap.sp, "run", side_effect=sp.CalledProcessError(1, "tar")) as invoked:
            with self.assertRaisesRegex(ValueError, "XZ"):
                bootstrap.toolchain()
            self.assertEqual(invoked.call_args.args[0], ("tar", "-tf", self.root/"7z.tar.xz", "7zz"))
            self.assertFalse((self.root/"llvm18").exists())

    def test_explicit_board_prefetch(self):
        self.addCleanup(os.umask, os.umask(0o077))
        with contextlib.chdir(fetch.SRC), mock.patch.dict(os.environ, Y700_ELDEN_SOURCE=str(self.root/"gone")), \
                mock.patch.object(pipeline, "fetch") as shared, mock.patch.object(pipeline, "environment"), \
                mock.patch.object(pipeline, "py") as launch, mock.patch.object(pipeline.platform, "machine", return_value="arm64"), \
                mock.patch.object(pipeline.platform, "system", return_value="Darwin"):
            with mock.patch.object(sys, "argv", ["pipeline.py", "fetch", "--offline"]), self.assertRaises(ValueError):
                pipeline.main()
            shared.assert_not_called()
            for stage in ("e", "i", "tm"):
                with self.subTest(stage=stage), mock.patch.object(sys, "argv", ["pipeline.py", stage, "--offline"]), \
                        mock.patch.object(pipeline, "fetch", side_effect=RuntimeError("shared dependencies")) as existing, \
                        self.assertRaisesRegex(RuntimeError, "shared dependencies"):
                    pipeline.main()
                existing.assert_called_once_with(True)
            with mock.patch.object(sys, "argv", ["pipeline.py", "verify", "--offline"]):
                pipeline.main()
            shared.assert_called_once_with(True)
            self.assertIn("--verify", launch.call_args.args)

    def test_exclusive_publication(self):
        import board_source
        staged, dest = self.root/"staged", self.root/"dest"
        staged.mkdir()
        dest.symlink_to(self.root/"missing")
        with self.assertRaises(FileExistsError):
            board_source.publish(staged, dest)
        self.assertTrue(staged.is_dir() and dest.is_symlink())
        dest.unlink()
        dest.mkdir()
        with self.assertRaises(FileExistsError):
            board_source.publish(staged, dest)
        self.assertTrue(staged.is_dir() and dest.is_dir())
        dest.rmdir()
        board_source.publish(staged, dest)
        self.assertTrue(dest.is_dir() and not staged.exists())

    def test_metal_stages(self):
        import metal_source
        self.addCleanup(os.umask, os.umask(0o077))
        with contextlib.chdir(fetch.SRC), mock.patch.dict(os.environ, PYTHONPATH="build-tools"), \
                mock.patch("board_source.prepare"), mock.patch.object(pipeline,"fetch"), \
                mock.patch.object(pipeline,"run",side_effect=RuntimeError("stop at integration suite")), \
                mock.patch.object(pipeline,"py"), mock.patch.object(pipeline.platform,"machine",return_value="arm64"), \
                mock.patch.object(pipeline.platform,"system",return_value="Darwin"), \
                mock.patch.object(metal_source,"prepare") as prepare, mock.patch.object(metal_source.bundle,"cached") as cached:
            for stage in ("fetch","tm","all","host","verify"):
                os.environ["PYTHONPATH"] = "build-tools"
                prepare.reset_mock()
                cached.reset_mock()
                with mock.patch.object(sys,"argv",["pipeline.py",stage,"--offline"]):
                    if stage in ("all","host"):
                        with self.assertRaisesRegex(RuntimeError,"stop at integration suite"):
                            pipeline.main()
                    else:
                        pipeline.main()
                if stage in ("host","verify"):
                    prepare.assert_not_called()
                else:
                    prepare.assert_called_once_with(True)
                if stage in ("tm","all"):
                    self.assertEqual(cached.call_args.kwargs["env"]["PYTHONPATH"],"build-tools")
                    self.assertEqual(os.environ["PYTHONPATH"],str(pipeline.I/"host-deps"))
                else:
                    cached.assert_not_called()

    def test_metal_source(self):
        import metal_source as source
        cache = self.root.resolve()/"cache"
        pin = sp.check_output(["git","-C",fetch.SRC,"rev-parse","HEAD"],text=True).strip()
        env = {"GIT_CONFIG_COUNT":"1", "GIT_CONFIG_KEY_0":f"url.{fetch.SRC.as_uri()}.insteadOf",
               "GIT_CONFIG_VALUE_0":source.URL, "GIT_ALLOW_PROTOCOL":"file"}
        with mock.patch.dict(os.environ,env), mock.patch.object(source.bundle,"CACHE",cache), \
                mock.patch.object(source.bundle.driver,"MESA",pin):
            dest = source.bundle.store_path()
            with self.assertRaises(ValueError):
                source.prepare(True)
            self.assertFalse(dest.exists())
            source.prepare(False)
            self.assertTrue(dest.is_dir())
            with mock.patch.dict(os.environ,GIT_ALLOW_PROTOCOL=""):
                source.prepare(True)
            other = self.root/"real"
            dest.rename(other)
            dest.symlink_to(other)
            with self.assertRaises(ValueError):
                source.prepare(True)
            dest.unlink()
            def race(stage, target):
                target.mkdir()
                publication(stage, target)
            publication = source.publish
            with mock.patch.object(source,"publish",race), self.assertRaises(FileExistsError):
                source.prepare(False)
            self.assertEqual(list(cache.iterdir()),[dest])
            self.assertEqual(list(dest.iterdir()),[])
            dest.rmdir()
            sp.run(["git","init","--bare","-q",dest],check=True)
            # Only the ref lives in this mirror. A healthy external object
            # directory must not make its offline verification succeed.
            ref = dest/"refs/verified/mesa"
            ref.parent.mkdir()
            ref.write_text(pin+"\n")
            if (other/"shallow").is_file():
                (dest/"shallow").write_bytes((other/"shallow").read_bytes())
            objects = str(other/"objects")
            for key in ("GIT_ALTERNATE_OBJECT_DIRECTORIES","GIT_OBJECT_DIRECTORY"):
                with mock.patch.dict(os.environ,{key:objects}), self.assertRaises((ValueError,sp.CalledProcessError)):
                    source.prepare(True)
            alt = dest/"objects/info/alternates"
            alt.parent.mkdir(exist_ok=True)
            alt.write_text(objects+"\n")
            with self.assertRaises(ValueError):
                source.prepare(True)
            with mock.patch.object(source.sp,"run",side_effect=AssertionError("borrowed objects")), self.assertRaises(ValueError):
                source.bundle.cached()
            alt.unlink()
            # A real commit object alone does not supply its tree.
            payload = sp.check_output(["git","-C",fetch.SRC,"cat-file","commit",pin])
            digest = sp.check_output(["git","-C",dest,"hash-object","-w","--stdin","-t","commit"],input=payload)
            self.assertEqual(digest.decode().strip(),pin)
            sp.run(["git","-C",dest,"update-ref","refs/verified/mesa",pin],check=True)
            with self.assertRaisesRegex(ValueError,"incomplete Mesa source"):
                source.prepare(True)

    def test_board_inputs_are_direct_and_model_bound(self):
        import board_source
        ci = board_source.ci
        board = self.root/"board"
        (board/"y700_ci").mkdir(parents=True)
        source = self.root/"source"
        source.mkdir()
        (source/"VERSION").write_bytes(b"fixture")
        digest = fetch.sha(source/"VERSION")
        pin = board/"y700_ci/baseline.toml"
        rev = "1"*40

        def manifest(model, name):
            pin.write_text(f'board = "{model}"\nelden = "{rev}"\n[elden_inputs]\n"{name}" = "{digest}"\n')

        with mock.patch.object(ci.elden, "ROOT", board), mock.patch.object(ci.elden.sp, "check_output", return_value=rev), \
                mock.patch.dict(os.environ, Y700_ELDEN_SOURCE=str(source)):
            manifest("TB322FC", "VERSION")
            with contextlib.redirect_stdout(io.StringIO()):
                board_source.prepare(True)
            for model in ("TB322FU", "tb322fc", "TB322FC "):
                manifest(model, "VERSION")
                with self.subTest(model=model), self.assertRaises(ValueError):
                    board_source.prepare(True)
            alias = self.root/"same"
            alias.write_bytes(b"fixture")
            (source/"alias").symlink_to(alias)
            (source/"second").hardlink_to(alias)
            for name in ("../same", str(alias), "./VERSION", "alias", "second"):
                manifest("TB322FC", name)
                with self.subTest(name=name), self.assertRaises(ValueError):
                    board_source.prepare(True)

    def stage_inputs(self, image):
        src = self.root/"original"
        src.mkdir()
        for script in ("patch_y700_touch.py", "patch_y700_gpu_bt.py"):
            (src/script).write_text("")
        self.enterContext(mock.patch.object(sys, "path", [str(fetch.SRC), *sys.path]))
        self.enterContext(mock.patch.dict(os.environ, Y700_ELDEN_SOURCE=str(self.root/"absent")))
        self.enterContext(mock.patch.dict(sys.modules, build_input=mock.Mock(), overlay=mock.Mock(), build_native=mock.Mock()))
        self.legacy = self.enterContext(mock.patch.object(bootstrap, "run"))
        self.extract = self.enterContext(mock.patch.object(sp, "check_output", side_effect=[image, bytes(12088)]))
        return src/"backups"

    def test_rebuild_rejects_same_length_touch_before_trimming(self):
        backups = self.stage_inputs(b"x" + bytes(258047))
        with self.assertRaisesRegex(ValueError, "firmware.*nt36536"):
            bootstrap.compile_stage(self.root)
        self.assertEqual(self.extract.call_count, 1)
        self.legacy.assert_not_called()
        self.assertFalse(backups.exists())

    def pinned_touch(self, image):
        backups = self.stage_inputs(image)
        from y700_touch_dma import candidate
        from y700_turnipmetal import board_firmware
        digest = hashlib.sha256(image).digest()
        lock = Path("pins/vendor-firmware.lock.toml")
        text = (board_firmware.BOARD/lock).read_text()
        (self.root/lock).parent.mkdir()
        (self.root/lock).write_text(text.replace(candidate.FIRMWARE.hex(), digest.hex()))
        self.enterContext(mock.patch.object(candidate, "FIRMWARE", digest))
        self.enterContext(mock.patch.object(board_firmware, "BOARD", self.root.resolve()))
        return backups

    def test_rebuild_requires_zero_touch_padding_even_with_matching_digest(self):
        backups = self.pinned_touch(bytes(258047) + b"x")
        with self.assertRaisesRegex(ValueError, "touch padding"):
            bootstrap.compile_stage(self.root)
        self.legacy.assert_not_called()
        self.assertFalse(backups.exists())

    def test_rebuild_refuses_an_unpinned_zap_before_the_legacy_patch(self):
        raw = b"x"*253952
        backups = self.pinned_touch(raw + bytes(4096))
        with self.assertRaisesRegex(ValueError, "firmware.*zap"):
            bootstrap.compile_stage(self.root)
        self.assertEqual(self.extract.call_args_list[0].args[0][-1], "Library/Firmware/novatek/nt36536-xn242.bin")
        self.assertEqual((backups/"touch_fw/novatek_ts_csot_3k_fw.bin").read_bytes(), raw)
        self.legacy.assert_not_called()
        self.assertFalse((backups/"gpu_fw").exists())

    def test_factory_list_membership(self):
        # An equal count is not proof that each required sensor is present.
        factory = pipeline.factory
        cfg = self.root/"etc/sensors/config"
        cfg.mkdir(parents=True)
        names = [key+".json" for key in sorted(factory.BOARD)] + [f"other{i}.json" for i in range(90)]
        for name in names + ["sns_dae.json"]:
            (cfg/name).write_text("{}")
        for i in (0, 100):
            wrong = names.copy()
            wrong[i] = wrong[i+1]
            (cfg/"json.lst").write_text("\n".join(wrong))
            with self.subTest(row=i), self.assertRaisesRegex(ValueError, "vendor list"):
                factory.factory(self.root)

    def test_board_snapshot(self):
        import board_source
        ci = board_source.ci
        board = self.root/"board"
        (board/"y700_ci").mkdir(parents=True)
        folder, remote = ci.SOURCES["elden"]
        dest = self.root/folder
        # Exercise the real checkout using this commit and a small public file.
        # Git can only use file transport, even if the substitution fails.
        rev = ci.git("rev-parse", "HEAD", root=fetch.SRC)
        pin = board/"y700_ci/baseline.toml"
        contents = f'board = "TB322FC"\nelden = "{rev}"\n[elden_inputs]\n"VERSION" = "{fetch.sha(fetch.SRC/"VERSION")}"\n'
        pin.write_text(contents)
        with contextlib.redirect_stdout(io.StringIO()), mock.patch.object(ci.elden, "ROOT", board), \
                mock.patch.dict(os.environ, {
                    "GIT_CONFIG_COUNT": "1", "GIT_ALLOW_PROTOCOL": "file",
                    "GIT_CONFIG_KEY_0": f"url.{fetch.SRC.as_uri()}.insteadOf",
                    "GIT_CONFIG_VALUE_0": "https://github.com/"+remote+".git"}):
            os.environ.pop("Y700_ELDEN_SOURCE", None)
            with mock.patch.object(ci, "checkout") as clone:
                with self.assertRaises(ValueError):
                    board_source.prepare(True)
                dest.symlink_to(self.root/"missing")
                with self.assertRaises(ValueError):
                    board_source.prepare(False)
                self.assertTrue(dest.is_symlink())
                dest.unlink()
                clone.assert_not_called()
            with mock.patch.object(ci, "checkout", side_effect=KeyboardInterrupt), self.assertRaises(KeyboardInterrupt):
                board_source.prepare(False)
            self.assertEqual(list(self.root.iterdir()), [board])
            pin.write_text(contents.replace(fetch.sha(fetch.SRC/"VERSION"), "0"*64))
            with self.assertRaises(ValueError):
                board_source.prepare(False)
            self.assertEqual(list(self.root.iterdir()), [board])
            pin.write_text(contents)
            original = ci.checkout

            def concurrent(*args):
                staged = original(*args)
                dest.mkdir()
                return staged

            with mock.patch.object(ci, "checkout", concurrent), self.assertRaises(FileExistsError):
                board_source.prepare(False)
            self.assertEqual(list(dest.iterdir()), [])
            dest.rmdir()
            board_source.prepare(False)
            self.assertEqual(ci.git("rev-parse", "HEAD", root=dest), rev)
            with mock.patch.object(ci, "checkout") as clone:
                board_source.prepare(True)
                with mock.patch.dict(os.environ, Y700_ELDEN_SOURCE=str(dest)):
                    board_source.prepare(False)
                    pin.write_text(contents.split('"VERSION"')[0])
                    with self.assertRaisesRegex(ValueError, "empty"):
                        board_source.prepare(True)
                    pin.write_text(contents.replace(rev, "0"*40))
                    with self.assertRaises(ValueError):
                        board_source.prepare(False)
                    pin.write_text(contents)
                    (dest/"VERSION").write_text("changed")
                    for offline in (True, False):
                        with self.assertRaises(ValueError):
                            board_source.prepare(offline)
                    self.assertEqual((dest/"VERSION").read_text(), "changed")
                clone.assert_not_called()

    def test_fresh_terminal(self):
        # Generate the real wrappers without downloading or installing a toolchain.
        root = self.root.resolve()
        for name in ("latest", "host", "lib", "llvm18/bin", "llvm18/lib"):
            (root/name).mkdir(parents=True)
        (root/"host/python3").symlink_to(sys.executable)
        (root/"lib/libzstd.1.dylib").touch()
        with mock.patch.multiple(bootstrap, ROOT=root, I=root/"peripheral-build/i", CONDA={}, run=mock.Mock()), \
                mock.patch.object(sp, "check_output", return_value=str(root)):
            bootstrap.toolchain()
        # The stand-in reports only the two selected arguments and local paths.
        bootstrap.script(root/"llvm18/bin/llvm-nm-18", 'echo "$1 $Y700_LLVM $Y700_UNICORN_PYTHON"')
        doc = (fetch.SRC/"y700_build/README.md").read_text()
        setup = doc.split("### 重建 I 的独立终端", 1)[1].split("```sh\n", 1)[1].split("```", 1)[0]
        probe = """python3 -B -c 'import sys, tomllib; print(sys.executable)'
llvm-nm probe
"""
        lines = sp.check_output(["bash", "-euc", setup+probe], cwd=root/"latest", text=True,
                                env={"PATH": str(root/"host")+":/usr/bin:/bin"}, timeout=10).splitlines()
        self.assertEqual(len(lines), 2)
        self.assertTrue(Path(lines[0]).samefile(sys.executable))
        self.assertEqual(lines[1], f"probe {root}/latest/../llvm18 /usr/bin/python3")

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

    def test_lun0_capacity_windows(self):
        # Inclusive 90% and 105% of decimal GB, in whole 4 KiB blocks.
        outside = [-1, 0]
        for gb, low, high in ((256, 56_250_000, 65_625_000),
                              (512, 112_500_000, 131_250_000),
                              (1024, 225_000_000, 262_500_000)):
            for total in (low, low+1, high-1, high):
                with self.subTest(gb=gb, blocks=total):
                    self.assertEqual(storage.capacity(total), gb)
            outside.extend((low-1, high+1))

        # Both elden planner cutoffs fall in gaps between the FC windows.
        for cutoff in (90_000_000, 180_000_000):
            outside.extend((cutoff-1, cutoff, cutoff+1))
        for total in outside:
            with self.subTest(blocks=total), self.assertRaisesRegex(ValueError, "unsupported LUN0 capacity"):
                storage.capacity(total)

    def test_matrix_binds_samples_by_capacity(self):
        nominal = {256: 61_935_616, 512: 123_871_232, 1024: 247_742_464}
        # The fixed v4 allocations sit between the stock prefix and backup GPT.
        fixed = (262_144, 2_048, 50_958_101)
        reserved = 5_972_392 + sum(fixed) + 5
        # Include the elden planner's synthetic sizes and non-nominal samples.
        for samples in ({}, {1024: 247_742_465}, {256: 61_388_995, 512: 123_871_231},
                        {256: 61_388_994, 512: 131_250_000, 1024: 225_000_000},
                        {256: 61_400_000, 512: 123_871_232, 1024: 247_742_464}):
            with self.subTest(samples=samples):
                rows = storage.matrix(samples)
                self.assertCountEqual([(r["ram_gb"], r["storage_gb"]) for r in rows],
                                      [(ram, gb) for gb in nominal for ram in (12, 16)])
                for row in rows:
                    gb = row["storage_gb"]
                    total = samples.get(gb, nominal[gb])
                    self.assertEqual(row["geometry"], "stock-gpt" if gb in samples else "model")
                    self.assertEqual(row["lun0_blocks"], total)
                    self.assertEqual((row["esp_blocks"], row["nvram_blocks"], row["macos_blocks"]), fixed)
                    self.assertEqual(row["unassigned_userdata_blocks"], total-reserved)
                    self.assertIs(row["hardware_tested"], False)

    def test_matrix_rejects_invalid_samples(self):
        for samples in ({256: 61_400_000, 1024: 123_871_232}, {512: 247_742_464}, {1000: 247_742_464}):
            with self.subTest(samples=samples), self.assertRaisesRegex(ValueError, "GPT filed under incorrect capacity"):
                storage.matrix(samples)
        with self.assertRaisesRegex(ValueError, "unsupported LUN0 capacity"):
            storage.matrix({1024: 180_000_001})
        # Recognized as 256 GB, but one block short of the 16 GiB reserve.
        with self.assertRaisesRegex(ValueError, "insufficient space"):
            storage.matrix({256: 61_388_993})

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

    def test_stock_pairs(self):
        # Synthetic entries and in-memory schema pins, never a device GPT.
        import hashlib
        block = storage.BLOCK
        for gb, blocks in storage.MODELS.items():
            folder = self.root/str(gb)
            folder.mkdir()
            for lun, count, total in ((0, 32, blocks), (4, 96, 1048576)):
                rows = bytearray(count*128)
                layout = [('fixture'+str(i), 6+i, 6+i) for i in range(15)]
                if lun == 4:
                    layout.append(('boot_a', 113318, 137893))
                layout.append(('end' if lun else 'userdata', 137894 if lun else storage.FIRST, total-6))
                for i, (name, start, end) in enumerate(layout):
                    struct.pack_into('<16s16sQQQ72s', rows, i*128, b'type', bytes([i+1])*16,
                                     start, end, 0, name.encode('utf-16-le'))
                digest = hashlib.sha256(b''.join(rows[i:i+16]+rows[i+32:i+40]+rows[i+56:i+128]
                                                 for i in range(0, len(rows), 128))).hexdigest()

                def write_pair(table, backup=False):
                    off, pos = (4*block, 0) if backup else (block, 2*block)
                    where = (total-1, 1, total-5) if backup else (1, total-1, 2)
                    data = bytearray((5 if backup else 6)*block)
                    data[pos:pos+len(table)] = table
                    struct.pack_into('<8sIIIIQQQQ16sQIII', data, off, b'EFI PART', 65536, 92, 0, 0,
                                     *where[:2], 6, total-6, b'disk', where[-1], count, 128, zlib.crc32(table))
                    struct.pack_into('<I', data, off+16, zlib.crc32(data[off:off+92]))
                    file = folder/(('secondary' if backup else 'primary')+str(lun)+'.bin')
                    file.write_bytes(data)
                    return file

                def reject_pair(table, reason):
                    # Both copies agree, with valid CRCs. Rejection must leave them intact.
                    files = write_pair(table), write_pair(table, True)
                    before = [file.read_bytes() for file in files]
                    with self.assertRaisesRegex(ValueError, reason):
                        storage.stock(folder, lun)
                    self.assertEqual([file.read_bytes() for file in files], before)

                # The pristine synthetic pair must fail against the real stock pins.
                with self.subTest(gb=gb, lun=lun, case='unpinned'):
                    reject_pair(rows, 'unexpected stock layout')

                with mock.patch.dict(storage.SCHEMAS, {lun: digest}):
                    primary = write_pair(rows)
                    backup = write_pair(rows, True)
                    saved = primary.read_bytes(), backup.read_bytes()
                    self.assertEqual(storage.stock(folder, lun), total)
                    self.assertEqual((primary.read_bytes(), backup.read_bytes()), saved)
                    # A valid CRC on each side cannot excuse a changed identity.
                    other = rows.copy()
                    other[14*128+16] ^= 128
                    write_pair(other, True)
                    with self.assertRaisesRegex(ValueError, 'inconsistent backup'):
                        storage.stock(folder, lun)
                    backup.write_bytes(saved[1][:-1])
                    with self.assertRaises(ValueError):
                        storage.stock(folder, lun)
                    other[16:32] = other[144:160]
                    write_pair(other)
                    write_pair(other, True)
                    with self.assertRaisesRegex(ValueError, 'partition ID'):
                        storage.stock(folder, lun)

                    # Keep the original fixture schema while changing one field.
                    name, _, end = layout[15]
                    for field, offset in (('type', 0), ('start', 32), ('name', 56)):
                        with self.subTest(gb=gb, partition=name, field=field):
                            other = rows.copy()
                            other[15*128+offset] ^= 1
                            reject_pair(other, 'unexpected stock layout')

                    # End LBAs are outside the digest. Shorten userdata or boot_a.
                    with self.subTest(gb=gb, partition=name, field='end'):
                        other = rows.copy()
                        struct.pack_into('<Q', other, 15*128+40, end-1)
                        reject_pair(other, 'unexpected boot partition' if lun else 'expected intact stock userdata')
            budget = storage.budget(blocks)
            self.assertEqual(budget['macos_blocks'], 50958101)
            self.assertGreater(budget['macos_blocks'], 36771835)
            self.assertGreaterEqual(budget['unassigned_userdata_blocks'], 16*storage.GIB)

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


class StoreInputs(unittest.TestCase):
    """The fixed FC layout as in-memory members, with no disk image or archive."""

    def setUp(self):
        block = storage.BLOCK
        self.files = {"macos_nvram.bin": bytes(8 << 20)}
        self.bitmap = bytearray(storage.BITMAP * block)
        self.segments = []
        # 28 one-page segments, with holes, a bitmap block transition and the last logical page.
        for i, page in enumerate([*range(0, 50, 2), 8*block-1, 8*block, storage.PAGES-1]):
            name = f"macos_seg_{i:03}.bin"
            data = self.files[name] = bytes([i+1])*block
            self.segments.append([page, 1, name, hashlib.sha256(data).hexdigest()])
            self.bitmap[page // 8] |= 1 << (page % 8)
        self.folder = mock.MagicMock(spec=Path)
        self.folder.__truediv__.side_effect = self.member

    def member(self, name):
        data = self.files[name]
        path = mock.Mock(spec=Path)
        path.name = name
        path.is_file.return_value = True
        path.is_symlink.return_value = False
        path.stat.return_value.st_size = len(data)
        path.read_bytes.return_value = data

        def read(mode):
            self.assertEqual(mode, "rb")
            return io.BytesIO(data)
        path.open.side_effect = read
        return path

    def audit(self, bitmap=None, **changes):
        meta = dict(logical=storage.LOGICAL, present=len(self.segments), segments=self.segments)
        layout = self.files["layout.json"] = json.dumps({**meta, **changes}).encode()
        bits = self.files["pages.bin"] = self.bitmap if bitmap is None else bitmap
        # Bind only the synthetic metadata so structural failures occur after real SHA-256 checks.
        with mock.patch.multiple(storage, LAYOUT=hashlib.sha256(layout).hexdigest(),
                                 MAP=hashlib.sha256(bits).hexdigest()):
            return storage.disk(self.folder)

    def test_unpinned_metadata_is_refused(self):
        self.audit()
        with self.assertRaisesRegex(ValueError, "unknown system layout"):
            storage.disk(self.folder)
        layout = hashlib.sha256(self.files["layout.json"]).hexdigest()
        with mock.patch.object(storage, "LAYOUT", layout):
            with self.assertRaisesRegex(ValueError, "digest mismatch: pages.bin"):
                storage.disk(self.folder)

    def test_fixed_store_fits_through_the_last_page(self):
        disk, block = storage.system_disk, storage.BLOCK
        meta = self.audit()
        self.assertEqual(meta["segments"], self.segments)
        header = disk.store_header(storage.PAGES, meta["present"])
        seed = bytes.fromhex(storage.packed_ramdisk.logical_hash(meta["logical"], []))
        self.assertEqual(len(header), block)
        self.assertEqual(struct.unpack_from("<32sII", header, 24), (seed, 1, zlib.crc32(header[:60])))
        self.assertEqual(struct.unpack_from("<IIQ", header, 72),
                         (disk.SELF_CONTAINED | disk.SYSTEM, 0, len(self.segments)))

        # Derive the first data block independently of Store.block() and the budget.
        width = 8*block
        first = 1 + (storage.PAGES + width-1)//width
        blocks = {0: header}
        for i in range(1, first):
            blocks[i] = self.bitmap[(i-1)*block:i*block]
        expected = {p: self.files[name] for p, _, name, _ in meta["segments"]}
        blocks.update({first+p: data for p, data in expected.items()})
        store = disk.Store(lambda numbers: {n: blocks[n] for n in numbers}, storage.PAGES)
        expected[1] = bytes(block)  # A hole must never issue a data read.
        self.assertEqual(store.window(0).read(list(expected)), expected)

        # Reduce a roomy synthetic budget to exactly its required free-space floor.
        row = storage.budget(2*storage.PAGES)
        minimum = row["lun0_blocks"] - row["unassigned_userdata_blocks"] + 16*storage.GIB
        count = storage.budget(minimum)["macos_blocks"]
        self.assertEqual(count, store.block(storage.PAGES-1)+1)
        self.assertEqual(disk.store_pages(count*block), storage.PAGES)
        for short in (1, block):
            self.assertEqual(disk.store_pages(count*block-short), storage.PAGES - disk.MIB//block)
        self.assertLess(disk.store_pages(meta["logical"]), storage.PAGES)
        with self.assertRaisesRegex(ValueError, "insufficient space"):
            storage.budget(minimum-1)

    def test_invalid_header_stops_before_bitmap(self):
        disk = storage.system_disk
        header = disk.store_header(storage.PAGES, len(self.segments))
        corrupt = bytearray(header)
        corrupt[124] ^= 1
        cases = [("blank", bytes(storage.BLOCK), "no installed"),
                 ("raw", b"NXSB"+bytes(storage.BLOCK-4), "no installed"),
                 ("extension CRC", corrupt, "no installed")]
        for flag in (disk.SELF_CONTAINED, disk.SYSTEM):
            partial = bytearray(header)
            struct.pack_into("<I", partial, 72, flag)
            struct.pack_into("<I", partial, 124, zlib.crc32(partial[:60]+partial[64:124]))
            cases.append((f"only flag {flag}", partial, "flags"))
        for case, data, error in cases:
            with self.subTest(case=case):
                read = mock.Mock(return_value={0: data})
                with self.assertRaisesRegex(ValueError, error):
                    disk.Store(read, storage.PAGES)
                read.assert_called_once_with([0])

    def test_bitmap_bounds_count_and_coverage(self):
        with self.assertRaisesRegex(ValueError, "wrong size: pages.bin"):
            self.audit(bitmap=self.bitmap[:-1])
        with self.assertRaisesRegex(ValueError, "system bitmap"):
            self.audit(present=len(self.segments)-1)
        # Move page zero without changing popcount, first into a hole, then into padding.
        for page, error in ((1, "unmapped pages"), (storage.PAGES, "system bitmap")):
            with self.subTest(page=page):
                bits = self.bitmap.copy()
                bits[0] ^= 1
                bits[page // 8] |= 1 << (page % 8)
                with self.assertRaisesRegex(ValueError, error):
                    self.audit(bitmap=bits)

    def test_segment_bounds_and_digest(self):
        with self.assertRaisesRegex(ValueError, "system geometry"):
            self.audit(logical=storage.LOGICAL-storage.BLOCK)
        with self.assertRaisesRegex(ValueError, "system geometry"):
            self.audit(segments=self.segments[:-1])
        for index, start in ((1, 0), (-1, storage.PAGES)):
            with self.subTest(index=index):
                segments = [row.copy() for row in self.segments]
                segments[index][0] = start
                with self.assertRaisesRegex(ValueError, "invalid system segment"):
                    self.audit(segments=segments)
        self.files[self.segments[-1][2]] = bytes(storage.BLOCK)
        with self.assertRaisesRegex(ValueError, "digest mismatch: macos_seg_027.bin"):
            self.audit()


if __name__ == "__main__":
    unittest.main()
