# SPDX-License-Identifier: LicenseRef-MITNC-1.0
"""Prepare the pinned 1.0 public sources and run the FC host gates on a clean checkout."""
import argparse
import hashlib
import os
from pathlib import Path
import re
import subprocess as sp
import sys
import tomllib

from evidence import ROOT, git

SOURCE = ROOT / "y700_turnipmetal/v100"
PINS = tomllib.loads((SOURCE / "inputs.toml").read_text())
SOURCES = ("system", "turnipmetal", "mesa")
LANES = ("chain", "display", "reference", "aggregate")


def prepare(parent):
    """No mutable branch or build cache is a test input. Preserve local checkouts."""
    for key in SOURCES:
        rev = PINS[key]["commit"]
        if not re.fullmatch("[0-9a-f]{40}", rev):
            raise ValueError("full TM100 commit required")
        name = "tm100-" + key
        setting = "Y700_TM100_" + key.upper()
        src = Path(os.environ.get(setting, ROOT.parent / name))
        if setting in os.environ and (not src.is_absolute() or not src.is_dir()):
            raise ValueError(setting + " must name an existing local Git repository")
        dst = parent / name
        if src.exists():
            sp.run(["git", "clone", "-q", "--no-hardlinks", "--no-checkout", src, dst], check=True)
        else:
            sp.run(["git", "init", "-q", dst], check=True)
            git("fetch", "--no-tags", "--depth=1", "-q", PINS[key]["url"], rev, root=dst)
        git("checkout", "-q", "--detach", rev, root=dst)
        if git("rev-parse", "HEAD", root=dst) != rev or git("status", "--porcelain", root=dst):
            raise ValueError("bad TM100 source: " + key)
    return {key: PINS[key]["commit"] for key in SOURCES}


def run(lane):
    out = Path(os.environ["OUT"]).resolve()
    system, metal, mesa = (ROOT.parent / ("tm100-" + name) for name in SOURCES)
    inputs = ["--system", system, "--turnipmetal", metal, "--mesa", mesa]
    board = ["--legacy", ROOT.parent / "turnip-upstream-015",
             "--elden", ROOT.parent / "chenyuhao0628-legion-y700"]

    def test(script, *args, **kwargs):
        return sp.run([sys.executable, "-Bu", SOURCE / script, *args], check=True, **kwargs)

    if lane == "reference":
        # Exercise the upstream fix itself, then replay old and new FC
        # sources against the same fixtures and their original assertions.
        test("reference_display_fix.py", "--system", system, "--turnipmetal", metal, "--out", out/"oneplus")
        test("panel_color_replay.py", "--system", system, *board, "--out", out/"color")
        test("portrait_replay.py", "--system", system, "--out", out/"portrait")
        test("legacy_replay_contract.py")
    elif lane == "aggregate":
        test("run.py", *inputs, "--report-dir", Path(os.environ["TM100_REPORT"]))
    elif lane == "display":
        test("run.py", *inputs, *board, "--display-out", out / "display")
        # This checks interoperability with the CLI, not publisher trust.
        data = (out/"display/display-verification.json").read_bytes()
        expected = hashlib.sha256(data).hexdigest()
        report = Path(os.environ["TM100_REPORT"]).parent/"display-verification.json"
        with report.open("xb") as stream:
            stream.write(data)
        sp.run([sys.executable, "-B", "-m", "unitoolkit", "candidate-status",
                "--display-report", report, "--expected-sha256", expected, "--json"],
               cwd=ROOT/"UniToolKit", check=True)
    elif lane == "chain":
        test("test_stage_inventory.py")
        test("test_target_object.py")
        test("test_driver_contract_gate.py", system)
        test("test_bundle.py", metal)
        tree = out / "paired"
        report = test("run.py", *inputs, *board, "--fc-source-root", tree, text=True, stdout=sp.PIPE).stdout
        print(report, end="")
        receipts = re.findall(r"FC_SOURCE_SHA256=([0-9a-f]{64}); FC_COMMIT=([0-9a-f]{40})$", report, re.M)
        if len(receipts) != 1 or receipts[0][1] != git("rev-parse", "HEAD"):
            raise ValueError("missing or mismatched FC source receipt")
        # test_fc_chain deliberately substitutes a freestanding leaf for each
        # linked unit. It exercises the receipt logic, never a target link.
        leaf = out / "fixture.o"
        sp.run(["clang", "-target", "arm64e-apple-macos26.0", "-ffreestanding",
                "-isysroot", str(out), "-c", "-x", "c", "-", "-o", leaf],
               input=b"int fixture(void) { return 1; }\n", check=True)
        test("test_fc_chain.py", tree, metal, leaf, *receipts[0])
    else:
        raise ValueError("unknown TM100 lane")


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("lane", choices=LANES)
    run(parser.parse_args().lane)
