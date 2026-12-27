#!/usr/bin/env python3
# SPDX-License-Identifier: LicenseRef-MITNC-1.0
"""Offline host-only scheduler recipe v1. No installation or export mode."""
import argparse
import os
from pathlib import Path
import subprocess as sp
import tempfile

import sources as src

HERE = Path(__file__).resolve().parent
SAN = ["-O1", "-fsanitize=address,undefined", "-fno-sanitize-recover=all"]
CXX = ["/usr/bin/clang++", "-std=c++23", "-Wall", "-Wextra", "-Werror", *SAN]
CC = ["/usr/bin/clang", "-std=c11", *SAN]
INCLUDES = (src.T, src.GPU, src.G, src.C, src.A, src.A + "tests", src.K, src.P, src.A + "platform/sm8750")
DIGEST = {
    "base15": "9f5e44f3bc71cccbb2f86b3d0f71d58cf8fc317d68bb21859991b1226fdf67a1",
    "fix15": "aef1e732ca70f401b7b08a612557ec79b2e7ac1d7184442ce7fd84f593bd4b00",
    "dual16": "8e20a89ec7a33654276bad564f5efdb9704792e08675bd3db07cf6e4efa99260",
    "quad17": "29703e5bce89c8177d9fcc4c9d4ef1f99a945a6b65e7829b12d5e93ebe366695",
    "flags16": "aa94eaada498e9077114add87afc5942d218a43d87bd02f5952fb17cad6e90e3",
    "isolate17": "1c4296db644719284e449da954a65f2325d3712663111106a29ecbb7c8a5a9c8",
}


def verify(stage, files):
    digest = src.fingerprint(files)
    if digest != DIGEST[stage]:
        raise ValueError(f"{stage} source digest mismatch: {digest}")
    return digest


def build(out, stage, files):
    digest = verify(stage, files)
    print(f"v1 {stage} {len(files)} files SHA256={digest}", flush=True)
    for name, content in files.items():
        dest = out / name
        dest.parent.mkdir(parents=True, exist_ok=True)
        dest.write_text(content)
    env = dict(os.environ, TMPDIR=str(out), CLANG_MODULE_CACHE_PATH=str(out / "modules"))

    def run(*cmd):
        sp.run(cmd, cwd=out, env=env, timeout=90, check=True)

    def test(exe, *args):
        run("./" + exe, *args)
        print("PASS", stage, exe, *args, flush=True)

    def red(exe, arg, reason):
        p = sp.run(["./" + exe, arg], cwd=out, env=env, timeout=30, capture_output=True, text=True)
        if (p.returncode != 1 or reason not in p.stdout + p.stderr or
                "Sanitizer" in p.stderr or "runtime error:" in p.stderr):
            raise RuntimeError(f"{stage} {arg} expected assertion {reason}, got {p.returncode}\n{p.stdout}{p.stderr}")
        print("RED", stage, arg, p.returncode, reason, flush=True)

    multi = src.RINGS in files
    four = stage in ("quad17", "isolate17")
    fixed = four or stage == "fix15"

    def units(target, fixture, paths):
        # GpuHost and XnuMemoryFixture use different IOReturn values. Never link across models.
        inc = out / target
        for h in ("IOKit/IOTypes.h", "IOKit/IOReturn.h", "IOKit/IOLib.h", "IOKit/IOBufferMemoryDescriptor.h",
                  "libkern/c++/OSObject.h", "kern/task.h", "kern/clock.h"):
            header = inc / h
            header.parent.mkdir(parents=True, exist_ok=True)
            header.write_text('#include "' + ("Adreno830HostClock.h" if h == "kern/clock.h" else fixture) + '"\n')
        flags = ["-DADRENO830_HOST_TEST", "-isystem", inc, "-I.", *("-I" + p for p in INCLUDES)]
        objects = {}
        for path in paths:
            obj = inc / (Path(path).stem + ".o")
            if obj.exists():
                raise ValueError(path)
            run(*(CC if path.endswith(".c") else CXX), *flags, "-c", path, "-o", obj)
            objects[path] = obj
        return flags, objects

    common = src.C_FILES + src.CORE + src.CONTEXT + src.CP + [src.HOST]
    if multi:
        common += [src.RINGS, src.POWER[0], src.A + "Adreno830Status.cpp"]
    device, objects = units("dev", "GpuHost.h", common)
    run(*CXX, *device, src.DEVICE, *objects.values(), "-pthread", "-o", "gpu-device")
    test("gpu-device")
    wire = stage in ("flags16", "isolate17")
    # The Objective-C++ SDK must not see the GPU fixture's IOKit doubles.
    run(*CXX, "-I.", "-I" + src.G, "-fobjc-arc", "-c", HERE / "test_finish.mm", "-o", "finish.o")
    run(*CXX, *device, f"-DHOST_FLAGS={int(wire)}", f"-DHOST_ISOLATE={int(stage == 'isolate17')}",
        f"-DHOST_RINGS={4 if four else 2 if multi else 1}", HERE / "test_device.cpp", "finish.o", "-framework", "Foundation",
        *objects.values(), "-pthread", "-o", "device")
    test("device", "submit")
    test("device", "frame")
    test("device", "predecessor")
    if stage == "isolate17":
        test("device", "isolate")
    else:
        test("device", "legacy")
    if multi:
        test("device", "desktop")
        test("device", "layout")
        test("device", "clocks")
        test("device", "inflight")
    elif stage == "base15":
        red("device", "desktop", "rig.ran == Tags{12, 11}")
    if four:
        test("device", "shares")
        test("device", "saturation")
        test("device", "exiting")
        if stage == "quad17":
            red("device", "isolate", "!app.slot(sibling.fault_slot)")
    elif stage == "dual16":
        red("device", "shares", "rig.onRing() == 2")
        red("device", "exiting", "rig.ring_failures == 1")
    if fixed:
        test("device", "budget")
    elif stage == "base15":
        red("device", "budget", "info.budget_bytes == 2*m")

    power, objs = units("power", "XnuMemoryFixture.h", src.POWER + src.IRQ + [src.HOST])

    def link(exe, main, paths):
        run(*CXX, *power, main, *(objs[p] for p in paths), "-pthread", "-o", exe)

    link("hang", src.T + "hang-recovery.cpp", src.POWER)
    test("hang")
    link("cx-interrupt", HERE / "test_irq.cpp", [src.POWER[0], *src.IRQ, src.HOST])
    test("cx-interrupt")
    if stage == "base15":
        red("cx-interrupt", "switch", "callbacks == 1 && !status")
    if multi:
        test("cx-interrupt", "switch")
        link("slumber", src.POWER_TEST, src.POWER)
        test("slumber")
    link("snapshot", HERE / "test_power.cpp", src.POWER)
    test("snapshot", "both")
    test("snapshot", "suspend")
    if fixed:
        for arg in ("cx", "gx", "nohook"):
            test("snapshot", arg)
    elif stage == "base15":
        red("snapshot", "cx", "banks == (cx ? 6u : 0u)")
        red("snapshot", "gx", "pipes[i] == (read ? 4u : 0u)")
        red("snapshot", "nohook", "pipes[i] == (read ? 4u : 0u)")


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    for v in src.PINS:
        parser.add_argument(f"--v{v}", type=Path, default=src.inputs()[v])
    parser.add_argument("--tmp", type=Path)
    parser.add_argument("--stage", choices=src.STAGES, action="append")
    args = parser.parse_args()
    trees = {v: getattr(args, f"v{v}") for v in src.PINS}
    local = {name: (HERE / name).read_bytes().decode() for name in (
        "run.py", "sources.py", "test_finish.mm", "test_device.cpp", "test_submit.inc",
        "test_rings.inc", "test_irq.cpp", "test_power.cpp")}
    print("host recipe v1 SHA256=" + src.fingerprint(local), flush=True)
    for stage in args.stage or src.STAGES:
        with tempfile.TemporaryDirectory(dir=args.tmp, prefix="rings-" + stage + "-") as name:
            build(Path(name).resolve(), stage, src.project(trees, stage))


if __name__ == "__main__":
    main()
