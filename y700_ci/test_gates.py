# SPDX-License-Identifier: LicenseRef-MITNC-1.0
"""Exercise the gate with broken inputs, failed builds and actual failing executables."""
import hashlib
import os
from pathlib import Path
import struct
import subprocess as sp
import sys
import tempfile
import unittest
from unittest.mock import patch

import run
import evidence
from evidence import ROOT
from run import complete, exercise, phase, plan
from readback import candidates, images

sys.path[:0] = [str(ROOT), str(ROOT/"y700_turnipmetal")]
import boot_policy
from y700_powerkit import cold, integration
from y700_touch_dma import candidate


def generated(tm03, profile):
    # Split over both the boot header and synthetic ADT, then use the actual writer.
    first, rest = boot_policy.CONTROL[:52], boot_policy.CONTROL[52:]
    if tm03:
        first.append("native-gop-display-shot=1")
    header = " ".join(first).encode().ljust(1024, b"\0")
    raw = (" ".join(rest)+" sm8750-sleep-state=2").encode()+b"\0"
    tree = struct.pack("<32sI", b"erhai-boot-args", len(raw))+raw+bytes(-len(raw) % 4)
    if profile:
        tree = integration.boot_tree(header, tree, profile)
    size, = struct.unpack_from("<I", tree, 32)
    return " ".join(first)+" "+tree[36:36+size-1].decode()


class Gates(unittest.TestCase):
    def test_elden_checkout(self):
        folder, remote = run.SOURCES["elden"]
        with tempfile.TemporaryDirectory() as tmp:
            root = Path(tmp).resolve()
            with patch.dict(os.environ, Y700_ELDEN_SOURCE=str(root/"missing")), patch("run.git") as git:
                with self.assertRaises(ValueError):
                    run.checkout(root, folder, evidence.baseline()["elden"], remote)
                git.assert_not_called()
            # A missing default cache still selects the pinned public fetch.
            with patch.object(run.elden, "ROOT", root/"board"), patch.dict(os.environ), patch("run.git") as git:
                os.environ.pop("Y700_ELDEN_SOURCE", None)
                git.side_effect = RuntimeError("mock fetch")
                rev = evidence.baseline()["elden"]
                with self.assertRaisesRegex(RuntimeError, "mock fetch"):
                    run.checkout(root, folder, rev, remote)
                git.assert_called_once_with("fetch", "-q", "--depth=1",
                                            "https://github.com/"+remote+".git", rev, root=root/folder)
            with patch.dict(os.environ, Y700_ELDEN_SOURCE=str(ROOT)):
                out = root/"check"
                out.mkdir()
                tip = evidence.git("rev-parse", "HEAD")
                rev = evidence.git("rev-parse", "HEAD^")
                staged = run.checkout(out, folder, rev, remote)
                self.assertEqual(evidence.git("rev-parse", "HEAD", root=staged), rev)
                self.assertEqual(evidence.git("rev-parse", "HEAD"), tip)
                self.assertNotIn("Y700_ELDEN_SOURCE", run.child_environment())

    def test_explicit_source_failures(self):
        folder, remote = run.SOURCES["elden"]
        pins = evidence.baseline()
        with tempfile.TemporaryDirectory() as tmp:
            root = Path(tmp).resolve()
            with patch.dict(os.environ, Y700_ELDEN_SOURCE=str(root/"missing")), patch("run.git") as git:
                git.side_effect = AssertionError("unexpected fetch")
                with self.subTest(case="both caches missing"), patch.object(run, "ROOT", root/"board"):
                    with self.assertRaises(ValueError):
                        for key, (name, repo) in run.SOURCES.items():
                            run.checkout(root, name, pins[key], repo)
                    git.assert_not_called()
                with self.subTest(case="unmounted"), patch.object(run.elden, "source", return_value=root/"gone"):
                    with patch.object(sp, "run") as invoke:
                        invoke.side_effect = sp.CalledProcessError(128, ["git", "clone"])
                        with self.assertRaises(sp.CalledProcessError):
                            run.checkout(root, folder, pins["elden"], remote)
                        invoke.assert_called_once_with(["git", "clone", "-q", "--no-hardlinks",
                                                        "--no-checkout", root/"gone", root/folder], check=True)
                    git.assert_not_called()

    def test_cold_inputs(self):
        folder, remote = run.SOURCES["elden"]
        with tempfile.TemporaryDirectory() as tmp:
            root = Path(tmp).resolve()
            source = run.elden.source()
            self.assertTrue(source.is_dir(), "a local elden checkout is required")
            donor = run.checkout(root, folder, evidence.baseline()["elden"], remote)
            board = donor/"boards/elden/board.toml"
            gop = board.with_name("gop.toml")
            display = donor/"patches/v0.15.0-elden/02-display-dpu-backlight.patch"
            expected = root/"good"
            with patch.dict(os.environ, Y700_ELDEN_SOURCE=str(donor)):
                cold.prepare(expected)
                files = (board, gop, display)
                for i, path in enumerate(files):
                    original = path.read_bytes()
                    path.write_bytes(original+b"\n")
                    with self.subTest(path=path.name), self.assertRaises(ValueError):
                        cold.prepare(root/("bad"+str(i)))
                    path.write_bytes(original)
                # Reuse exactly the same bytes under a different revision.
                wrong = root/"other"
                sp.run(["git", "clone", "--no-checkout", "--no-hardlinks", "-q", ROOT, wrong], check=True)
                for path in files:
                    target = wrong/path.relative_to(donor)
                    target.parent.mkdir(parents=True, exist_ok=True)
                    target.write_bytes(path.read_bytes())
                with patch.dict(os.environ, Y700_ELDEN_SOURCE=str(wrong)), self.assertRaises(ValueError):
                    cold.prepare(root/"wrong")

                invoke = sp.run

                def after_validation(argv, **kwargs):
                    if any(Path(str(arg)).name == "board-header.py" for arg in argv):
                        for path in files:
                            path.write_bytes(b"changed after validation")
                    return invoke(argv, **kwargs)

                with patch.object(sp, "run", after_validation):
                    cold.prepare(root/"actual")
                self.assertEqual(display.read_bytes(), b"changed after validation")
                for name in ("ErhaiDpuBoard.h", "DpuCold.h", "DpuSlices.cpp"):
                    self.assertEqual((expected/name).read_bytes(), (root/"actual"/name).read_bytes())

    def test_spi_input(self):
        folder, remote = run.SOURCES["elden"]
        with tempfile.TemporaryDirectory() as tmp:
            root = Path(tmp).resolve()
            self.assertTrue(run.elden.source().is_dir())
            donor = run.checkout(root, folder, evidence.baseline()["elden"], remote)
            source = donor/"patches/v0.15.0-elden/03-touch-pen-vkbd.patch"
            wrong = root/"different"
            sp.run(["git", "clone", "--no-checkout", "--no-hardlinks", "-q", ROOT, wrong], check=True)
            other = wrong/source.relative_to(donor)
            other.parent.mkdir(parents=True)
            original = source.read_bytes()
            other.write_bytes(original)
            with patch.dict(os.environ, Y700_ELDEN_SOURCE=str(wrong)), self.assertRaises(ValueError):
                candidate.stage(root/"rejected")
            with patch.dict(os.environ, Y700_ELDEN_SOURCE=str(donor)):
                source.write_bytes(original+b"\n")
                with self.assertRaises(ValueError):
                    candidate.stage(root/"rejected")
                self.assertFalse((root/"rejected").exists())
                source.write_bytes(original)
                read = Path.read_bytes

                def late_change(path):
                    data = read(path)
                    if path == source:
                        path.write_bytes(b"changed after reading")
                    return data

                with patch.object(Path, "read_bytes", late_change):
                    staged = candidate.stage(root/"accepted")
                self.assertEqual(source.read_bytes(), b"changed after reading")
                self.assertIn("dmaPreWaitUs", (staged/"GeniSpi.h").read_text())
                body = (staged/"DmaTransport.inc").read_text()
                self.assertIn("chooseDmaSpiClock(kDmaTargetSpiHz,", body)
                self.assertEqual(body.count("const uintptr_t line = dcacheLineBytes();"), 3)
                for forbidden in ("dmaRequestedHz", "mmioWrRelaxed", "delayUsFast", "fastNowUs",
                                  "dmaStepDownToSafeClock", "geniDfsInfo", "EldenVirtualKbd", "EldenPen"):
                    self.assertNotIn(forbidden, body)
                self.assertIn("rxSkip, rxWant, &diag);", body)
                self.assertIn("dmaStopFailed", body)

    def test_isolated_candidates(self):
        for flags in (
            "--panel-144",
            "--powerkit panel --touch-dma-burst",
            "--tm03 --touch-gpio-control",
            "--tm03 --powerkit safe --touch-dma-burst",
            "--tm03 --powerkit charge --touch-gpio-control",
            "--tm03 --ports --touch-gpio-control --touch-dma-burst",
            "--tm03 --powerkit full --panel-144 --touch-dma-burst",
            "--tm03 --powerkit panel --panel-144 --touch-gpio-control",
        ):
            with self.subTest(flags=flags):
                result = sp.run([sys.executable, "-B", ROOT/"y700_turnipmetal/lab.py",
                                 "--host-only", *flags.split()], text=True, capture_output=True)
                self.assertEqual(result.returncode, 2, result.stderr)
                self.assertIn("lab.py: error:", result.stderr)
                self.assertNotIn("unrecognized arguments", result.stderr)

    def test_wrong_image(self):
        with tempfile.TemporaryDirectory() as folder:
            root = Path(folder).resolve()
            digests = {}
            for profile in ("base", *integration.PROFILES):
                tree = root if profile == "base" else root/"PowerKit-05"
                path = tree/profile/"EFI/DARWIN/BOOT.BIN"
                path.parent.mkdir(parents=True)
                path.write_bytes(profile.encode())
                digests[profile] = hashlib.sha256(path.read_bytes()).hexdigest()
            files = images(root, digests)
            files[2].write_bytes(files[1].read_bytes())
            with self.assertRaisesRegex(ValueError, "charge"):
                images(root, digests)

    def test_experiment_controls(self):
        with tempfile.TemporaryDirectory() as folder:
            root = Path(folder).resolve()
            controls, expected = [], {}
            for prefix in ("original", "panel-144", "touch-gpio", "touch-burst"):
                for profile in (("panel",) if prefix.startswith("touch") else ("base", *integration.PROFILES)):
                    directory = root/prefix
                    if not prefix.startswith("touch"):
                        directory /= "base" if profile == "base" else "PowerKit-05/"+profile
                    boot = directory/"EFI/DARWIN/BOOT.BIN"
                    boot.parent.mkdir(parents=True)
                    boot.write_text(prefix+profile)
                    (directory/"boot-args.txt").write_text(profile)
                    (boot.parent/"erhai-sensors.pack").write_bytes(b"pack")
                    if prefix == "original":
                        controls.append(boot)
                    else:
                        expected[str(directory.relative_to(root))] = hashlib.sha256(boot.read_bytes()).hexdigest()
            files, hashes = candidates(root, controls)
            self.assertEqual(hashes, expected)
            self.assertEqual(len(files), 7)
            files[-1].write_bytes(files[-2].read_bytes())
            with self.assertRaisesRegex(ValueError, "duplicate candidate"):
                candidates(root, controls)
            (root/"touch-gpio/boot-args.txt").write_text("safe")
            with self.assertRaisesRegex(ValueError, "boot-args"):
                candidates(root, controls)
            (root/"panel-144/base/EFI/DARWIN/erhai-sensors.pack").write_bytes(b"different")
            with self.assertRaisesRegex(ValueError, "sensors"):
                candidates(root, controls)

    def test_acceptance(self):
        meta = evidence.baseline()
        readme = (ROOT/"README.md").read_text()
        evidence.verify(meta, readme)
        sha = meta["stable_source"]
        with self.assertRaises(ValueError):
            evidence.verify(meta, readme.replace(sha, "0"*40)+"\nHistory "+sha)
        with self.assertRaises(ValueError):
            evidence.verify(meta, readme.replace(meta["acceptance"], ""))
        for change in (dict(stable_source="0"*40), dict(hardware="pass"), dict(evidence="host"),
                       dict(acceptance=""), dict(boot_sha256={}), dict(toolkit_tag="external")):
            with self.subTest(change=change), self.assertRaises(ValueError):
                evidence.verify(meta | change, readme)

    def test_board_and_ota(self):
        attempts = []
        for tm03 in (False, True):
            for profile in (None, *integration.PROFILES):
                command = generated(tm03, profile)
                boot_policy.validate(command, tm03=tm03, profile=profile)
                mode = "ota" if profile else "base"
                attempts.append((mode, command, "accept"))
                for wrong in (None, *integration.PROFILES):
                    if wrong != profile:
                        with self.assertRaises(ValueError):
                            boot_policy.validate(command, tm03=tm03, profile=wrong)
                with self.assertRaises(ValueError):
                    boot_policy.validate(command, tm03=not tm03, profile=profile)
                bad = [command+" ys=1", command+" unknown=1", command+" sm8750-sleep-state=3",
                       command.replace("sm8750-sleep=", "sm8750-slep="),
                       command.replace("erhai-boot-guard=360", "erhai-boot-guard=15"),
                       command.replace("ys=1 ", "")]
                if profile:
                    bad.append(command.replace("elden-touch-dma=1", "elden-touch-dma=0")
                               if profile in ("panel", "full") else
                               command.replace("elden-touch-dma=0", "elden-touch-dma=1"))
                    bad.append(command.replace("sm8750-sleep-cancel=1 ", ""))
                else:
                    attempts.append(("ota", command, "refuse"))
                for corrupted in bad:
                    with self.assertRaises(ValueError):
                        boot_policy.validate(corrupted, tm03=tm03, profile=profile)
                    attempts.append((mode, corrupted, "refuse"))
        with tempfile.TemporaryDirectory() as folder:
            binary = Path(folder)/"ota-policy"
            sp.run(["xcrun", "swiftc", "-swift-version", "5", "-warnings-as-errors",
                    ROOT/"y700_ota/Bundle.swift", ROOT/"y700_ci/main.swift", "-o", binary], check=True)
            result = sp.check_output([binary], input="".join(f"{m}\t{s}\n" for m, s, _ in attempts), text=True)
            self.assertEqual(result.splitlines(), [v for _, _, v in attempts])

    def test_no_session(self):
        ok = {"name": "suite", "compile": "pass", "run": "pass"}
        self.assertFalse(complete([], []))
        self.assertFalse(complete(["suite"], []))
        self.assertFalse(complete(["suite", "second"], [ok]))
        self.assertFalse(complete(["suite"]*2, [ok]*2))
        self.assertFalse(complete(["suite"], [ok | dict(run="skipped")]))
        self.assertTrue(complete(["suite"], [ok]))
        with self.assertRaises(ValueError):
            plan({"upstream": [], "groups": {}})

    def test_broken_suites(self):
        with tempfile.TemporaryDirectory() as folder:
            out = Path(folder)
            env = dict(os.environ, OUT=folder)

            def attempt(code=None):
                recipe = None
                if code is not None:
                    (out/"test.c").write_text(code)
                    recipe = {"run": "cc -fsanitize=address,undefined test.c -o $OUT/t && $OUT/t"}
                return exercise("suite", out, out, env, out/"test.log", recipe=recipe)

            self.assertEqual(attempt()["compile"], "missing")
            self.assertEqual(attempt("bad syntax")["run"], "not-run")
            failed = attempt("int main(void) { return 42; }")
            self.assertEqual((failed["compile"], failed["run"]), ("pass", "exit 42"))
            self.assertFalse(complete(["suite"], [failed]))
            self.assertTrue(complete(["suite"], [attempt("int main(void) { return 0; }")]))
            for i, script in enumerate((":", "echo SKIP unavailable", "echo 'Ran 0 tests in 0s'",
                                        "echo 'OK (skipped=1)'")):
                row = exercise("suite", out, out, env, out/f"skip{i}.log", script=script)
                self.assertFalse(complete(["suite"], [row]))
            self.assertEqual(phase(["bash", "-c", "sleep 5 & wait"], out, env, out/"wait.log", .05), "timeout")
            self.assertIn("cannot start", phase([out/"missing"], out, env, out/"wait.log", 1))


if __name__ == "__main__":
    unittest.main()
