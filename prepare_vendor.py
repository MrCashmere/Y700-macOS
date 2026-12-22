#!/usr/bin/env python3
"""Restore omitted upstream inputs from a local checkout of the pinned revision."""
import argparse
import hashlib
import subprocess
from pathlib import Path

REVISION = "190aa67ffd3069f0e4b33e0123f2e9b8c246e615"
PREFIX = "firmware/vendor/erhai/"
EXTRA = (
    "drivers/soc/display/Sm8750Dpu/DpuScaleLut.h",
    "drivers/board/erhai/backlight/vendor/display_brightness_config_P_D.xml",
)
ROOT = Path(__file__).resolve().parent / "y700-macos"


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("checkout", type=Path, help="local upstream Git checkout")
    parser.add_argument("--boot-only", action="store_true", help="only restore SecParti.cfg")
    args = parser.parse_args()

    def git(*argv):
        return subprocess.check_output(["git", "-C", str(args.checkout), *argv])

    if git("rev-parse", REVISION + "^{commit}").decode().strip() != REVISION:
        raise SystemExit("Missing pinned upstream commit")
    count = 0
    for entry in git("ls-tree", "-r", "-z", REVISION, "--", PREFIX, *EXTRA).split(b"\0"):
        if not entry:
            continue
        ref, name = entry.decode().split("\t", 1)
        mode, kind, oid = ref.split()
        path = ROOT / name
        if not (name.startswith(PREFIX) or name in EXTRA) or kind != "blob" or mode != "100644":
            raise SystemExit(f"Unexpected input {name}")
        if not path.resolve().is_relative_to(ROOT.resolve()):
            raise SystemExit(f"Path escapes vendor directory: {name}")
        if args.boot_only and name != PREFIX + "SecParti.cfg":
            continue
        if name.endswith((".license", ".gitattributes", "LICENSE.qcom", "NOTICE.qcom")):
            continue
        if path.exists():
            continue  # Preserve local TB322FU replacements.
        data = git("cat-file", "blob", oid)
        if hashlib.sha1(b"blob " + str(len(data)).encode() + b"\0" + data).hexdigest() != oid:
            raise SystemExit(f"Unexpected contents for {name}")
        path.parent.mkdir(parents=True, exist_ok=True)
        with path.open("xb") as dest:
            dest.write(data)
        count += 1
    if not (ROOT / PREFIX / "SecParti.cfg").is_file():
        raise SystemExit("Boot configuration missing")
    print(f"Restored {count} local inputs. Existing files were left untouched.")


if __name__ == "__main__":
    main()
