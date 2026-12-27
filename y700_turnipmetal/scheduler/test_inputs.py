# SPDX-License-Identifier: LicenseRef-MITNC-1.0
"""Offline rejection tests for the host recipe. Mutations only affect in-memory data."""
from pathlib import Path
from unittest.mock import patch

import run
import sources as src


def rejects(action, reason):
    try:
        action()
    except ValueError as error:
        if reason not in str(error):
            raise
        print("REJECT", error)
        return
    raise AssertionError(f"expected {reason}")


def test_inputs():
    trees = src.inputs()
    stages = {name: src.project(trees, name) for name in src.STAGES}
    for name, files in stages.items():
        run.verify(name, files)
        frame = src.GPU + "GpuFrame.h"
        if files[frame] != stages["base15"][frame] or "GpuWindow" in files[src.ABI] or src.C + "GpuWindows.cpp" in files:
            raise AssertionError(name)
        if name not in ("flags16", "isolate17") and files[src.ABI] != stages["base15"][src.ABI]:
            raise AssertionError("v15 ABI changed")
        if name in ("quad17", "isolate17"):
            if ("200+8*i)-rig.ran.begin()<20" not in files[src.DEVICE] or
                    "config_.busyMs" not in files[src.A + "A830Recovery.cpp"]):
                raise AssertionError("progress bound or busy watchdog changed")

    for left, right, path in (
        ("dual16", "flags16", src.ABI), ("quad17", "isolate17", src.ABI),
        ("dual16", "flags16", "submit.inc"), ("isolate17", "flags16", "finish.inc"),
        ("quad17", "isolate17", src.C + "GpuDevice.cpp"),
        ("isolate17", "quad17", src.C + "GpuScheduler.cpp"),
        ("quad17", "dual16", src.RINGS), ("base15", "fix15", "snapshot.inc"),
    ):
        mix = {**stages[left], path: stages[right][path]}
        rejects(lambda: run.verify(left, mix), "source digest mismatch")

    rejects(lambda: src.project({**trees, 15: trees[16]}, "base15"), "HEAD mismatch")
    read = Path.read_bytes
    for path, stage, reason in (
        (trees[15] / src.C / "GpuScheduler.cpp", "base15", "input digest mismatch"),
        (trees[17] / "userland/metal/driver/Submissions.mm", "isolate17", "input mismatch"),
        (trees[16] / src.RINGS, "dual16", "differs from the projected source"),
    ):
        with patch.object(Path, "read_bytes", lambda p: read(p) + (b"\n" if p == path else b"")):
            rejects(lambda: src.project(trees, stage), reason)
    print("PASS 12 rejection cases")


if __name__ == "__main__":
    test_inputs()
