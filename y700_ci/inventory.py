# SPDX-License-Identifier: LicenseRef-MITNC-1.0
"""Protect the published host jobs and account for changes across a release."""
from pathlib import Path
import re
import shlex
import subprocess as sp
import tomllib

from evidence import git

# Last public plan before the inventory gate. An edited manifest cannot redefine its own minimum.
BASE = "e43bd75fc4dd4b916bb848d6443ad666254efa8d"
MANIFEST = "y700_ci/suites.toml"
ASSERT = re.compile(r"\b(?:CHECK|REQUIRE|ASSERT\w*|assert\w*|static_assert)\b")
MAIN = re.compile(r"\bmain\s*\([^;{}]*\)\s*\{")


def preserve(suites, baseline):
    if missing := set(baseline["upstream"]) - set(suites["upstream"]):
        raise ValueError(f"deleted upstream tests: {sorted(missing)}")
    for group, jobs in baseline["groups"].items():
        for name, command in jobs.items():
            if suites["groups"][group].get(name) != command:
                raise ValueError(f"deleted or replaced test: {group}.{name}")


def program(path, body):
    p = Path(path)
    named = p.stem in {"test", "tests"} or p.stem.startswith("test_") or p.stem.endswith("_test")
    if p.suffix in {".py", ".sh"}:
        return named or ("tests" in p.parts and "__main__" in body)
    if p.suffix in {".c", ".cc", ".cpp", ".cxx", ".m", ".mm", ".swift"}:
        return named or ("tests" in p.parts and (MAIN.search(body) or p.name == "main.swift"))
    return False


def check_files(current, previous, coverage):
    owners = {}
    for label, files in coverage.items():
        for path in files:
            if not path.endswith("/"):
                owners.setdefault(path, []).append(label)
    for path, body in current.items():
        old = previous.get(path, "")
        if not (program(path, body or "") or program(path, old)):
            continue
        if body is None or not program(path, body) or (MAIN.search(old) and not MAIN.search(body)):
            raise ValueError("deleted test, review required: " + path)
        if len(ASSERT.findall(body)) < len(ASSERT.findall(old)):
            raise ValueError("removed assertion, review required: " + path)
        if path not in owners:
            raise ValueError("unregistered host test: " + path)
    return owners


def touched(names, coverage, changes):
    return [name for name in names if any(
        path == item or (item.endswith("/") and path.startswith(item) and not path.endswith((".md", ".license")))
        for path in changes for item in coverage.get(name, []))]


def audit(root, suites, base):
    def paths(*args):
        data = sp.check_output(["git", "-C", root, *args], text=True)
        return set(filter(None, data.split("\0")))

    base = git("rev-parse", "--verify", "--end-of-options", base+"^{commit}", root=root)
    git("merge-base", "--is-ancestor", base, "HEAD", root=root)
    preserve(suites, tomllib.loads(git("show", f"{base}:{MANIFEST}", root=root)))
    # --no-renames sees both sides. Include a touch followed by a revert in the range.
    changed = paths("log", "--format=", "--name-only", "-z", "--no-renames", "-m", base+"..HEAD")
    changed |= paths("diff", "--name-only", "-z", "--no-renames", "HEAD")
    changed |= paths("ls-files", "--others", "--exclude-standard", "-z")
    before = paths("ls-tree", "-r", "--name-only", "-z", base)
    published = paths("ls-tree", "-r", "--name-only", "-z", BASE)
    files = paths("ls-files", "--cached", "--others", "--exclude-standard", "-z")
    # A later --base must not grandfather a new, never-registered executable.
    inspect = changed | (files - published) | (published - files)
    coverage = {}
    for group, jobs in suites["groups"].items():
        for name, command in jobs.items():
            label = group+"."+name
            inputs = list(suites.get("inputs", {}).get(label, []))
            args = shlex.split(command)
            if args[0] in ("python3", "bash"):
                inputs.append(next(arg for arg in args[1:] if not arg.startswith("-")))
            for path in inputs:
                if not (root/path).exists():
                    raise ValueError("missing test input: "+path)
            coverage[label] = inputs
    if unknown := suites.get("inputs", {}).keys() - coverage.keys():
        raise ValueError(f"test input without a job: {sorted(unknown)}")
    current, previous = {}, {}
    for path in sorted(inspect):
        if not (program(path, "") or "tests" in Path(path).parts):
            continue
        if Path(path).suffix not in {".py", ".sh", ".c", ".cc", ".cpp", ".cxx", ".m", ".mm", ".swift"}:
            continue
        current[path] = (root/path).read_text() if (root/path).is_file() else None
        if path in before or path in published:
            previous[path] = git("show", f"{base if path in before else BASE}:{path}", root=root)
    owners = check_files(current, previous, coverage)
    outside = sorted(p for p in published & files if p not in owners and program(p, ""))
    return {"base": base, "touched": touched(coverage, coverage, changed), "owners": owners,
            "historical_outside_public_inventory": outside,
            "scope": "changed test programs and public jobs, all public jobs required"}
