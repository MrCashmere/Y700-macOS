# SPDX-License-Identifier: LicenseRef-MITNC-1.0
"""Compare the designated baseline field with the commit that published the readback."""
from pathlib import Path
import re
import subprocess
import tomllib

ROOT = Path(__file__).resolve().parents[1]
RECORD = "y700_turnipmetal/RECOVERY-03.md"
TITLE = "**TM03 离线基线**"


def git(*args, root=ROOT):
    return subprocess.check_output(["git", "-C", root, *args], text=True).strip()


def baseline():
    return tomllib.loads((ROOT/"y700_ci/baseline.toml").read_text())


def verify(meta, readme):
    # Use the history of the evidence file, never an arbitrary SHA in README/history.
    commit = git("log", "-1", "--format=%H", "--", RECORD)
    if not commit or meta.get("stable_source") != commit:
        raise ValueError("stale stable_source")
    document = git("show", f"{commit}:{RECORD}")
    section = document.split("\n## ", 2)[1]
    link = RECORD + "#" + section.splitlines()[0]
    rows = re.findall(r"^\| (基础版|safe|charge|panel|full) \| \d+ \| `([a-f0-9]{64})` \|$", section, re.M)
    images = {"base" if name == "基础版" else name: digest for name, digest in rows}
    if (set(images) != {"base", "safe", "charge", "panel", "full"} or len(rows) != len(images)
            or meta.get("boot_sha256") != images or meta.get("acceptance") != link
            or (ROOT/RECORD).read_text().strip() != document):
        raise ValueError("unmatched image or acceptance record")
    if (meta.get("board"), meta.get("toolkit_tag"), meta.get("evidence"), meta.get("hardware")) != (
            "TB322FC", "", "offline-readback", "pending"):
        raise ValueError("wrong board, toolkit or evidence level")
    fields = [s for s in readme.splitlines() if s.startswith(TITLE)]
    source = f"[{commit[:7]}](https://github.com/MrCashmere/Y700-macOS/commit/{commit})"
    if (len(fields) != 1 or not fields[0].removeprefix(TITLE).strip().startswith(source)
            or fields[0].count("/commit/") != 1 or f"]({link})" not in fields[0]):
        raise ValueError("missing, stale or ambiguous README baseline")
