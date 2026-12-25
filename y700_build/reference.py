# SPDX-License-Identifier: LicenseRef-MITNC-1.0
"""Rebuild the E reference KC. Keep the original v4 desktop until the graphics swap."""
import os
import sys
import tempfile
from pathlib import Path
from bootstrap import SRC, ROOT, E, PRIVATE, V4, check, sha, environment

KC = "80216e05e1360dead2aa896c4c300987b4eb428ffa38a4eeabdd517585cd3df7"


def main(source):
    environment()
    check(sha(source) == V4, "unexpected original container")
    os.environ.update(Y700_E_BOOT=str(source), Y700_E_SHA256=V4)
    sys.path.insert(0, str(SRC/"y700_peripherals"))
    import importlib.util
    spec = importlib.util.spec_from_file_location("board_builder", SRC/"y700_peripherals/build.py")
    build = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(build)
    E.parent.mkdir(parents=True, exist_ok=True)
    PRIVATE.mkdir(parents=True, exist_ok=True)
    with tempfile.TemporaryDirectory() as folder:
        kc = build.reference(Path(folder).resolve(), E.parent/"reference.log")
    old, dt, rd, tc = build.gate.payload(source)
    check(len(kc) == len(old) and build.sha(kc) == KC, "E kernel differs from reference")
    content = source.read_bytes()[:1040] + kc + dt + rd + tc
    E.write_bytes(content)
    check(tuple(build.gate.payload(E)) == (kc, dt, rd, tc), "E round trip")
    (PRIVATE/"E.sha256").write_text(sha(E)+"\n")
    print("PASS E reference", sha(E))


if __name__ == "__main__":
    main(Path(sys.argv[1]).resolve())
