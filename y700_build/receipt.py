# SPDX-License-Identifier: LicenseRef-MITNC-1.0
"""Bind a local I build to its independently checked contents across APFS repacks."""
import hashlib
import json
import os
from pathlib import Path
import subprocess
import sys

from factory import FACTORY_SHA
from fetch import check, sha, SRC

REFERENCE = "8d373d7018553428461c0b5e43c6d54501ef9e489b84e90df396c508557e4aac"
NAMES = ("EFI/DARWIN/BOOT.BIN", "EFI/DARWIN/erhai-sensors.pack", "project.packed",
         "project.trustcache", "boot-args.txt", "SHA256SUMS")


def validate(base, kernel_digest):
    sys.path.insert(0, str(SRC/"y700-macos/image"))
    import trust_gate as gate
    import packed_ramdisk as packed
    root = SRC.parent
    e = root/"settings/candidate/E-dual-settings.BOOT.BIN"
    check(sha(e) == REFERENCE, "unrecognized E rebuild")
    for key in ("Y700_E_SHA256", "Y700_E_BOOT", "Y700_E_DUAL"):
        check(not os.environ.get(key), f"unset {key} for a clean build")
    check((root/"peripheral-build/private/E.sha256").read_text().strip() == REFERENCE, "E identity")
    path = base/"combined"
    hashes = {name: sha(path/name) for name in NAMES}
    hashes["VERSION"] = sha(base/"apps-exp/VERSION")
    check(hashes[NAMES[1]] == FACTORY_SHA, "only factory sensor defaults are portable")
    kc, _, rd, tc = gate.payload(path/NAMES[0])
    check(hashlib.sha256(kc).hexdigest() == kernel_digest, "unexpected I kernel")
    _, _, original_rd, original_tc = gate.payload(e)
    seed, project = packed.split(rd)
    check(seed == packed.split(original_rd)[0], "Data seed changed")
    check(gate.modules(tc)[1:] == gate.modules(original_tc)[1:], "system inventory changed")
    check(project == (path/"project.packed").read_bytes(), "mismatched I Project")
    # Recheck the embedded APFS tree against the build, including every file,
    # executable identity, Apple layer, board module, USB flag and touch path.
    subprocess.run([sys.executable, "-B", SRC/"y700_peripherals/verify.py"], check=True,
                   env=dict(os.environ, Y700_BUILD_OUT=str(base)))
    return hashes


def record(base, kernel_digest):
    values = validate(base, kernel_digest)
    with (base/"verified-i.json").open("x") as f:
        json.dump(values, f, sort_keys=True, indent=2)


def reload(base, kernel_digest):
    saved = json.loads((base/"verified-i.json").read_text())
    check(saved == validate(base, kernel_digest), "I changed after verification")
    return saved[NAMES[0]], saved["project.packed"]
