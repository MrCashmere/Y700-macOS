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


def images(root, expected):
    files = []
    for profile in ("base", "safe", "charge", "panel", "full"):
        directory = root/profile if profile == "base" else root/"PowerKit-05"/profile
        boot = directory/"EFI/DARWIN/BOOT.BIN"
        if boot.resolve() != boot or not boot.is_file():
            raise ValueError(f"missing or indirect image: {profile}")
        with boot.open("rb") as stream:
            if hashlib.file_digest(stream, "sha256").hexdigest() != expected[profile]:
                raise ValueError(f"unexpected image: {profile}")
        files.append(boot)
    return files


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("directory", type=Path)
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
    print(json.dumps({"kind": "offline-readback", "hardware_tested": False,
                      "verifier": git("rev-parse", "HEAD"), "modified": bool(git("status", "--porcelain")),
                      "stable_source": meta["stable_source"], "boot_sha256": meta["boot_sha256"]}))


if __name__ == "__main__":
    main()
