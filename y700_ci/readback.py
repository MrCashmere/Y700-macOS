#!/usr/bin/env python3
# SPDX-License-Identifier: LicenseRef-MITNC-1.0
"""Local only. Reopen the pinned TM03 base and four PowerKit builds, then run OTA fixtures."""
import argparse
import hashlib
import json
from pathlib import Path
import subprocess as sp
import sys

from evidence import ROOT, baseline, git, verify

PROFILES = ("safe", "charge", "panel", "full")


def images(root, expected):
    files = []
    for profile in ("base", *PROFILES):
        directory = root/profile if profile == "base" else root/"PowerKit-05"/profile
        boot = directory/"EFI/DARWIN/BOOT.BIN"
        if boot.resolve() != boot or not boot.is_file():
            raise ValueError(f"missing or indirect image: {profile}")
        with boot.open("rb") as stream:
            if hashlib.file_digest(stream, "sha256").hexdigest() != expected[profile]:
                raise ValueError(f"unexpected image: {profile}")
        files.append(boot)
    return files


def candidates(root, controls):
    """Compare each experiment with the same policy on the four-rate build."""
    panel = root/"panel-144"
    directories = [panel/"base", *(panel/"PowerKit-05"/p for p in PROFILES),
                   root/"touch-gpio", root/"touch-burst"]
    files = []
    hashes = {}
    touch_control = controls[1 + PROFILES.index("panel")]
    for path, control in zip(directories, [*controls, touch_control, touch_control], strict=True):
        for name in ("boot-args.txt", "EFI/DARWIN/erhai-sensors.pack"):
            file = path/name
            if file.resolve() != file or file.read_bytes() != (control.parents[2]/name).read_bytes():
                raise ValueError(f"candidate changed {file}")
        boot = path/"EFI/DARWIN/BOOT.BIN"
        if boot.resolve() != boot or not boot.is_file():
            raise ValueError(f"missing or indirect candidate: {boot}")
        with boot.open("rb") as stream:
            digest = hashlib.file_digest(stream, "sha256").hexdigest()
        if digest in hashes.values():
            raise ValueError(f"duplicate candidate: {boot}")
        hashes[str(path.relative_to(root))] = digest
        files.append(boot)
    return files, hashes


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("directory", type=Path)
    parser.add_argument("--candidates", type=Path, help="additional five display and two touch builds")
    args = parser.parse_args()
    if not __debug__:
        parser.error("enable assertions")
    meta = baseline()
    verify(meta, (ROOT/"README.md").read_text())
    root = args.directory.resolve()
    files = images(root, meta["boot_sha256"])
    lab = [sys.executable, "-Bu", "y700_turnipmetal/lab.py", "--tm03"]
    for command in ([*lab, "--verify", root/"base"],
                    [*lab, "--powerkit", "all", "--verify", root/"PowerKit-05"],
                    ["bash", "y700_ota/test.sh", *files]):
        sp.run(command, cwd=ROOT, check=True)
    images(root, meta["boot_sha256"])
    extra = {}
    if args.candidates:
        folder = args.candidates.resolve()
        more, extra = candidates(folder, files)
        if set(extra.values()) & set(meta["boot_sha256"].values()):
            raise ValueError("a candidate is a baseline image")
        panel = folder/"panel-144"
        for flags in (["--panel-144", "--verify", panel/"base"],
                      ["--panel-144", "--powerkit", "all", "--verify", panel/"PowerKit-05"],
                      ["--touch-gpio-control", "--powerkit", "panel", "--verify", folder/"touch-gpio"],
                      ["--touch-dma-burst", "--powerkit", "panel", "--verify", folder/"touch-burst"]):
            sp.run([*lab, *flags], cwd=ROOT, check=True)
        sp.run(["bash", "y700_ota/test.sh", *more], cwd=ROOT, check=True)
        images(root, meta["boot_sha256"])
        if candidates(folder, files)[1] != extra:
            raise ValueError("candidate changed during readback")
    print(json.dumps({"kind": "offline-readback", "hardware_tested": False,
                      "verifier": git("rev-parse", "HEAD"), "modified": bool(git("status", "--porcelain")),
                      "stable_source": meta["stable_source"], "boot_sha256": meta["boot_sha256"],
                      "candidate_sha256": extra}))


if __name__ == "__main__":
    main()
