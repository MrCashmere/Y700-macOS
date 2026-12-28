#!/usr/bin/env python3
# SPDX-License-Identifier: LicenseRef-MITNC-1.0
"""Rebuild the tool ZIP from HEAD and test its contents before distributing it."""
import argparse
import hashlib
import io
import os
from pathlib import Path
import re
import subprocess as sp
import sys
import tempfile
import zipfile

ROOT = Path(__file__).resolve().parents[1]
NOTICES = ("NOTICE", "LICENSES/LicenseRef-MITNC-1.1.txt")
REFERENCES = ("y700-macos/drivers/soc/sensors/make-erhai-sensor-pack.py", "y700_sdhc/make_y700_sensor_pack.py")


def git(*args):
    return sp.check_output(["git", "--no-replace-objects", "-C", ROOT, *args])


def same_files(directory, expected):
    if directory.is_symlink() or not directory.is_dir() or {p.name for p in directory.iterdir()} != expected.keys():
        raise ValueError(f"unexpected release directory: {directory}")
    for name, data in expected.items():
        path = directory/name
        if path.is_symlink() or not path.is_file() or path.read_bytes() != data:
            raise ValueError(f"release differs from the checked sources: {name}")


def verify(work, supplied, tag):
    commit = git("rev-parse", "--verify", "HEAD").decode().strip()
    source = work/"source"
    files = git("ls-tree", "-r", "--name-only", "-z", commit, "--", "UniToolKit").decode().rstrip("\0").split("\0")
    payload = {}
    for name in [*files, "VERSION", "CANDIDATE_VERSION", *NOTICES]:
        data = git("show", f"{commit}:{name}")
        path = source/name
        path.parent.mkdir(parents=True, exist_ok=True)
        path.write_bytes(data)
        if name not in ("VERSION", "CANDIDATE_VERSION"):
            payload["UniToolKit/"+name if name in NOTICES else name] = data
    version = (source/"UniToolKit/VERSION").read_text().strip()
    name = f"UniToolKit-{version}.zip"
    env = {k: v for k, v in os.environ.items() if not k.startswith("PYTHON")}

    def cli(home, *args):
        return sp.check_output([sys.executable, "-B", "-m", "unitoolkit", *args], cwd=home, env=env, text=True).strip()

    def build(home, dest):
        cli(home, "release", "--out", dest, *(["--tag", tag] if tag else []))

    dist = work/"original"
    build(source/"UniToolKit", dist)
    expected = {f: (dist/f).read_bytes() for f in (name, name+".sha256", "SHA256SUMS", "RELEASE_NOTES.md")}
    same_files(dist, expected)
    if supplied is not None:
        same_files(supplied, expected)
    digest = hashlib.sha256(expected[name]).hexdigest()
    cli(source/"UniToolKit", "verify-release", dist/name, "--expected-sha256", digest)

    # Only execute bytes that matched the Git snapshot. The two independent
    # reference programs live beside the unpacked tree, never inside the ZIP.
    extracted = work/"extracted"
    with zipfile.ZipFile(io.BytesIO(expected[name])) as z:
        if set(z.namelist()) != set(payload) | {"SHA256SUMS", "UniToolKit/SHA256SUMS"}:
            raise ValueError("the archive does not contain exactly the tracked tool and its notices")
        for member, data in payload.items():
            if z.read(member) != data:
                raise ValueError(f"not the committed file: {member}")
            path = extracted/member
            path.parent.mkdir(parents=True, exist_ok=True)
            path.write_bytes(data)
        (extracted/"UniToolKit/SHA256SUMS").write_bytes(z.read("UniToolKit/SHA256SUMS"))
    for ref in REFERENCES:
        path = extracted/ref
        path.parent.mkdir(parents=True, exist_ok=True)
        path.write_bytes(git("show", f"{commit}:{ref}"))
    home = extracted/"UniToolKit"
    if cli(home, "--version") != "UniToolKit "+version:
        raise ValueError("unexpected tool version")
    result = sp.run([sys.executable, "-IB", "test_unitoolkit.py"], cwd=home, env=env,
                    text=True, capture_output=True, timeout=120)
    summary = re.search(r"^Ran ([1-9]\d*) tests in .+\n\nOK\s*\Z", result.stderr, re.M)
    if result.returncode or not summary or not all(
            re.search(r"^" + test + r" .* \.\.\. ok$", result.stderr, re.M)
            for test in ("test_reference_generator_matches", "test_ext4_reader_matches_repository_parser")):
        raise RuntimeError(f"archive tests failed or incomplete (exit {result.returncode})\n{result.stderr}")
    build(home, work/"repacked")
    same_files(work/"repacked", expected)
    print("checked independent rebuild only" if supplied is None else f"checked supplied directory {supplied.resolve().name}")
    print("release label", tag or "none")
    for filename, data in sorted(expected.items()):
        print(f"{hashlib.sha256(data).hexdigest()}  {filename}")
    print(f"PASS {name} SHA-256 {digest} at {commit}, {summary[1]} tests, both references, four files identical")


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("directory", type=Path, nargs="?", help="check four supplied files against the Git rebuild")
    parser.add_argument("--tag", help="same optional release label as the original build")
    args = parser.parse_args()
    with tempfile.TemporaryDirectory() as tmp:
        verify(Path(tmp).resolve(), args.directory, args.tag)
