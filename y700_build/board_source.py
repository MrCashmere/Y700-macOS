# SPDX-License-Identifier: LicenseRef-MITNC-1.0
"""Prepare the pinned elden inputs for the explicit workspace fetch."""
import os
from pathlib import Path
import sys
import tempfile

from fetch import SRC, check, sha
from publication import publish

sys.path.insert(0, str(SRC/"y700_ci"))
import run as ci


def prepare(offline):
    dest = ci.elden.source()
    pins = ci.baseline()
    check(pins["elden_inputs"], "empty elden input manifest")
    folder, remote = ci.SOURCES["elden"]
    check(not dest.is_symlink(), "indirect elden checkout")
    if dest.exists():
        # A clean CI clone could hide a different HEAD or edited inputs.
        for name in pins["elden_inputs"]:
            ci.elden.read(name)
    else:
        check(not offline and "Y700_ELDEN_SOURCE" not in os.environ, "missing local elden checkout")
        with tempfile.TemporaryDirectory(dir=dest.parent) as tmp:
            staged = ci.checkout(Path(tmp), folder, pins["elden"], remote)
            for name, digest in pins["elden_inputs"].items():
                check(sha(staged/name) == digest, "unexpected elden input: " + name)
            publish(staged, dest)
    print("PASS elden", pins["elden"])
