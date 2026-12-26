# SPDX-License-Identifier: LicenseRef-MITNC-1.0
"""Exercise the gate with broken inputs, failed builds and actual failing executables."""
import hashlib
import os
from pathlib import Path
import runpy
import struct
import subprocess as sp
import sys
import tempfile
import tomllib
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


# Public I inputs before the graphics replacement. Keep the original split
# and the old aliases independent of both validators and the converter.
# y700_build/reference.py preserves the v4 header with USB shell off.
# The generic tools/build default differs. The board transforms are
# display_args(), sleep_boot_args() and split_boot_args().
I_HEAD = b" ".join(b"""
sheng-smp=1 native-ufs-root=1 offline-apfs-load=1 rootauth=0 sm8750-wifi-iova=1 sm8750-wifi-phy=3
sm8750-wifi-sheng=0x7b sm8750-wifi-country=CN data-persist=2 sm8750-bt=1 bt_pcie_srs=2
bt-transport-override=3 sm8750-usb-shell=0 sm8750-rotate=3 ywl=0 ywa=1 ywn=1 pstore-console=0xafffa0000
pstore-console-size=0x40000 vm_compressor=4 sm8750-usb=2 yut=0 sm8750-usb-net=1 ynt=1
droidvm-timebase-hz=24000000 sm8750-gpu=2 ygu=1 panic_on_crash_disabled=1 acm_fastsim=1 sm8750-wifi=8
stdio-log=apfs_boot_util sm8750-gpu-mem=paged ygw=1536 sm8750-gpu-idle=2 ygd=8 yg=1 sm8750-dpu=2 yf=4 yl=1 ys=1
erhai-buttons=1 sm8750-cpuidle=2 sm8750-rtc=1 sm8750-rtc-sdam-offset=0xbc
erhai-reset-cause-sdam=0x6e erhai-panic-record=0xafff20100 sm8750-policy=2 sm8750-gpu-cohtest=1 y7bl=2 sm8750-video=6
yvv=1 erhai-port-events=1 yuh=1 sm8750-usbhost=4 yhh=6 yha=1 sm8750-usb-hid=1 erhai-boot-guard=360
""".split())
I_TAIL = b" ".join(b"""
erhai-boot-guard-exec=WindowServer erhai-reset-to=normal project-image=1 sm8750-sleep=1 sm8750-sleep-state=2
sm8750-llcc-island=0 sm8750-llcc-island-live=1 sm8750-sleep-hall-gpio=0 sm8750-gpu-suspend=1
native-ufs-suspend=1 sm8750-torch=2 sm8750-sensors=4 keepsyms=1
""".split())


def adt(args):
    raw = args+b"\0"
    return struct.pack("<32sI", b"erhai-boot-args", len(raw))+raw+bytes(-len(raw) % 4)


def converted(tm03, head=I_HEAD):
    with patch.dict(os.environ):
        os.environ.pop("Y700_TM03", None)
        if tm03:
            os.environ["Y700_TM03"] = "1"
        return boot_policy.graphics_head(head.ljust(1024, b"\0"))


def generated(tm03, profile):
    header = converted(tm03)
    tree = adt(I_TAIL)
    if profile:
        tree = integration.boot_tree(header, tree, profile)
    return boot_policy.command_line(header, tree)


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

    def test_graphics_header(self):
        split = runpy.run_path(str(ROOT/"y700-macos/tools/boot-build-kc.py"))["split_boot_args"]
        self.assertEqual(split((I_HEAD+b" "+I_TAIL).decode()), (I_HEAD, I_TAIL.decode()))
        fields = I_HEAD.split()
        self.assertEqual((len(fields), len(I_HEAD)), (58, 879))
        reserve = b"sm8750-gpu-mem-ws-reserve-mib=1536"
        expected = fields[:26]+fields[27:31]+[reserve]+fields[35:47]+fields[48:]
        self.assertEqual(len(expected), 53)
        shot = b"native-gop-display-shot=1"
        for tm03 in (False, True):
            header = converted(tm03)
            wanted = b" ".join(expected+([shot] if tm03 else []))
            self.assertLess(len(wanted), 896)
            self.assertEqual(header, wanted.ljust(1024, b"\0"))
            self.assertEqual(boot_policy.command_line(header, adt(I_TAIL)), (wanted+b" "+I_TAIL).decode())
            # Leave room for long duplicate keys so the size check alone
            # cannot make these negative controls pass.
            shorter = I_HEAD[I_HEAD.index(b"droidvm-timebase-hz="):]
            for i in (26, 31, 32, 33, 34, 47):
                old = fields[i]
                other = old.partition(b"=")[0]+b"=0"
                for bad in (I_HEAD.replace(old, other), shorter+b" "+old, shorter+b" "+other,
                            I_HEAD.replace(b" "+old, b"")):
                    with self.subTest(tm03=tm03, token=old), self.assertRaises(ValueError):
                        converted(tm03, bad)
            for extra in (reserve, shot):
                with self.assertRaises(ValueError):
                    converted(tm03, shorter+b" "+extra)
            self.assertTrue(converted(tm03, I_HEAD+b" pad=12345678901").rstrip(b"\0"))
            for bad in (I_HEAD+b" pad=123456789012", I_HEAD.replace(b" yg=1", b"\0yg=1")):
                with self.assertRaises(ValueError):
                    converted(tm03, bad)
            with self.assertRaises(ValueError):
                boot_policy.graphics_head(I_HEAD)
            with self.assertRaises(AssertionError):
                integration.boot_tree(header, adt(I_TAIL+b" "+reserve), "panel")
            self.assertEqual(converted(tm03), header)

    def test_graphics_consumers(self):
        names = b"""sm8750-gpu-mem-ws-reserve-mib sm8750-gpu-suspend sm8750-gpu-suspend-rails
                    sm8750-llcc-island sm8750-gpu-idle-ms pagani-gpu-llcc pagani-gpu-ifpc sm8750-%s""".split()
        live = b"sm8750-llcc-island-live"
        gpu = b"\0"+b"\0".join(names)+b"\0"
        kernel = b"\0"+live+b"\0"
        check = boot_policy.verify_graphics
        check(gpu, kernel)
        for name in names:
            with self.subTest(key=name), self.assertRaisesRegex(ValueError, name.decode()):
                check(gpu.replace(name+b"\0", name+b"=1\0"), kernel+name+b"\0")
        with self.assertRaisesRegex(ValueError, live.decode()):
            check(gpu+kernel, b"\0PM: read "+live+b"=1\0")
        for old in (b"ygu", b"ygd", b"ygw", b"sm8750-gpu-user-vm", b"sm8750-gpu-mem", b"sm8750-gpu-idle", b"pagani-gpu-cohtest",
                    b"sm8750-gpu-idle-ddr", b"sm8750-gpu-wire-workers", b"sm8750-gpu-cohtest"):
            with self.assertRaisesRegex(ValueError, old.decode()):
                check(gpu+old+b"\0", kernel)
        check(gpu, kernel)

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
                bad.extend(command+" "+arg for arg in (
                    "ygw=1536", "ygu=1", "ygd=8", "sm8750-gpu-user-vm=1", "sm8750-gpu-mem=paged", "sm8750-gpu-idle=2",
                    "sm8750-gpu-idle-ddr=8", "sm8750-gpu-wire-workers=4", "sm8750-gpu-cohtest=1",
                    "sm8750-gpu-ifpc=1", "sm8750-gpu-llcc=1", "sm8750-power-delay=20",
                    "sm8750-gpu-llcc=1 sm8750-gpu-cohtest=1 sm8750-power-delay=20",
                    "sm8750-gpu-mem-ws-reserve-mib=1536", "sm8750-gpu-mem-ws-reserve-mib=512"))
                bad.extend(command.replace(key, wrong) for key, wrong in (
                    ("reserve-mib=1536", "reserve-mib=512"), ("llcc-island=0", "llcc-island=1"),
                    ("llcc-island-live=1", "llcc-island-live=0"), ("sm8750-gpu-suspend=1", "sm8750-gpu-suspend=0")))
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

    def test_tm03_groups(self):
        suites = tomllib.loads((ROOT/"y700_ci/suites.toml").read_text())
        names, _ = plan(suites)
        group = suites["groups"]["tm03"]
        for name in ("board", "media", "gpu", "display"):
            self.assertEqual(names.count("tm03."+name), 1)
            with patch.dict(group):
                del group[name]
                with self.assertRaises(ValueError):
                    plan(suites)
                group[name] = group["board" if name != "board" else "gpu"]
                with self.assertRaises(ValueError):
                    plan(suites)

    def test_upstream_execution_record(self):
        with tempfile.TemporaryDirectory() as folder:
            out = Path(folder)
            env = dict(os.environ, OUT=folder)
            recipe = {'run': 'cc -fsanitize=address,undefined test.c -o $OUT/t && $OUT/t'}
            for label, body, status in [('silent', 'return 0;', 'pass'), ('failure', 'return 42;', 'exit 42'),
                                        ('skipped', 'puts("SKIP fixture"); return 0;', 'skipped: SKIP fixture')]:
                (out/'test.c').write_text('#include <stdio.h>\nint main(void) {' + body + '}\n')
                log = out/(label+'.log')
                row = exercise(label, out, out, env, log, recipe=recipe)
                self.assertEqual(row['run'], status)
                binary = hashlib.sha256((out/'t').read_bytes()).hexdigest()
                self.assertEqual(row['executable_sha256'], binary)
                self.assertEqual(log.read_text().splitlines()[-1],
                                 f'[runner] {label} compile=pass executable_sha256={binary} run={status}')
                self.assertEqual(complete([label], [row]), label=='silent')
            missing = {'run': 'true -fsanitize=address,undefined && $OUT/t'}
            empty = out/'empty'
            empty.mkdir()
            row = exercise('missing', empty, empty, dict(env, OUT=str(empty)), out/'missing.log', recipe=missing)
            self.assertEqual(row['run'], 'not-run')
            self.assertNotIn('executable_sha256', row)
            self.assertFalse(complete(['missing'], [row]))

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
