#!/usr/bin/env python3
# SPDX-License-Identifier: LicenseRef-MITNC-1.0
"""Run the public TM03 suite from clean, isolated Git snapshots. Never build an image."""
import argparse
import hashlib
import json
import os
from pathlib import Path
import platform
import re
import shlex
import signal
import subprocess as sp
import sys
import tempfile
import time
import tomllib

import comparison
import elden
import inventory
import tm100
from evidence import ROOT, baseline, git, verify

SOURCES = {
    # Resolve an explicit local board source before any upstream download.
    "elden": (elden.FOLDER, "chenyuhao0628/legion-y700-gen4-macos"),
    "upstream": ("turnip-upstream-015", "yzddmr6/onepluspad-2pro-macos"),
}
GROUPS = {"gates", "control", "tm03", "ports", "powerkit", "candidates", "tm100"}


def checkout(parent, folder, rev, remote=None):
    if not re.fullmatch("[0-9a-f]{40}", rev):
        raise ValueError("full commit required")
    dst = parent/folder
    src = ROOT if remote is None else ROOT.parent/folder
    if remote and folder == elden.FOLDER:
        src = elden.source()
    if not remote or (folder == elden.FOLDER and "Y700_ELDEN_SOURCE" in os.environ) or src.exists():
        sp.run(["git", "clone", "-q", "--no-hardlinks", "--no-checkout", src, dst], check=True)
    else:
        sp.run(["git", "init", "-q", dst], check=True)
        git("fetch", "-q", "--depth=1", "https://github.com/"+remote+".git", rev, root=dst)
    git("checkout", "-q", "--detach", rev, root=dst)
    if git("rev-parse", "HEAD", root=dst) != rev or git("status", "--porcelain", root=dst):
        raise ValueError(f"bad snapshot: {folder}")
    return dst


def phase(command, cwd, env, log, timeout):
    with log.open("ab") as stream:
        try:
            p = sp.Popen(command, cwd=cwd, env=env, stdout=stream, stderr=sp.STDOUT, start_new_session=True)
        except OSError as error:
            return f"cannot start: {error}"
        try:
            code = p.wait(timeout=timeout)
        except sp.TimeoutExpired:
            os.killpg(p.pid, signal.SIGKILL)
            p.wait()
            return "timeout"
    return "pass" if code == 0 else f"exit {code}"


def exercise(name, cwd, out, env, log, *, recipe=None, script=None, timeout=180):
    row = {"name": name, "compile": "not-run", "run": "not-run"}
    if recipe is not None:
        # These selected recipes end with exactly one test invocation. Fail closed
        # if the pinned command changes shape, needs additional inputs or is absent.
        source = recipe["run"].strip()
        match = re.fullmatch(r'(.+)(?:\n| && )"?\$OUT/t"?', source, re.S)
        if not match or recipe.get("needs") or "-fsanitize=address,undefined" not in source:
            row["compile"] = "unsupported recipe"
            return row
        row["compile"] = phase(["bash", "-euo", "pipefail", "-c", match[1]], cwd, env, log, timeout)
        if row["compile"] != "pass":
            return row
        binary = out/"t"
        if binary.is_symlink() or not binary.is_file() or not binary.stat().st_size or not os.access(binary, os.X_OK):
            row["compile"] = "missing executable"
            return row
        with binary.open("rb") as stream:
            row["executable_sha256"] = hashlib.file_digest(stream, "sha256").hexdigest()
        run = [binary]
    elif script:
        row["compile"] = "integrated"
        run = ["bash", "-euo", "pipefail", "-c", script]
    else:
        row["compile"] = "missing"
        return row
    row["run"] = phase(run, cwd, env, log, timeout)
    if row["run"] == "pass":
        output = log.read_text(errors="replace")
        skipped = re.search(r"^[ \t]*(?:SKIP(?:PED)?\b|Ran 0 tests\b|OK \(skipped=|.*\b[1-9]\d* skipped\b).*$", output, re.M | re.I)
        if skipped:
            row["run"] = "skipped: "+skipped[0][:250]
        elif script and not output.strip():
            row["run"] = "empty session"
    # Some upstream assertion binaries are silent on success. Record the
    # executable and observed outcome only after checking the original output.
    if recipe is not None:
        with log.open("a", encoding="utf-8") as stream:
            stream.write(f"\n[runner] {name} compile={row['compile']} "
                         f"executable_sha256={row['executable_sha256']} run={row['run']}\n")
    return row


def passed(row):
    return row["compile"] in ("pass", "integrated") and row["run"] == "pass"


def complete(names, rows):
    return (bool(names) and len(names) == len(set(names)) and
            [r["name"] for r in rows] == names and all(map(passed, rows)))


def plan(suites):
    if (not suites.get("upstream") or set(suites.get("groups", {})) != GROUPS
            or not all(suites["groups"].values())):
        raise ValueError("empty or incomplete public test plan")
    for part in ("board", "media", "gpu", "display"):
        command = "python3 -Bu y700_ci/models.py tm03-" + part
        if suites["groups"]["tm03"].get(part) != command:
            raise ValueError("missing or mismatched TM03 test group: " + part)
    for lane in tm100.LANES:
        if suites["groups"]["tm100"].get(lane) != "python3 -Bu y700_ci/tm100.py " + lane:
            raise ValueError("missing or mismatched TM100 lane: " + lane)
    jobs = [("upstream", name, None) for name in suites["upstream"]]
    jobs += [(group, name, script) for group, group_jobs in suites["groups"].items()
             for name, script in group_jobs.items()]
    names = [group+"."+name for group, name, _ in jobs]
    if len(names) != len(set(names)) or not all(re.fullmatch(r"[\w.-]+", n) for n in names):
        raise ValueError("invalid suite names")
    for part in ("a830", "sensors", "portable", "inventory"):
        command = "python3 -B y700_ci/test_inventory.py" if part == "inventory" else "python3 -Bu y700_ci/host_models.py "+part
        if suites["groups"]["gates"].get(part) != command:
            raise ValueError("missing or mismatched inventory job: "+part)
    inventory.preserve(suites, tomllib.loads(git("show", f"{inventory.BASE}:{inventory.MANIFEST}")))
    return names, jobs


def save(dest, report):
    rows = report["results"]
    report["passed"] = sum(map(passed, rows))
    report["compiled"] = sum(r["compile"] == "pass" for r in rows)
    report["integrated"] = sum(r["compile"] == "integrated" for r in rows)
    report["not_run"] = len(report["planned"])-len(rows)+sum(r["run"] == "not-run" for r in rows)
    report["status"] = "pass" if complete(report["planned"], rows) else "fail"
    (dest/"report.json").write_text(json.dumps(report, indent=2)+"\n")


def child_environment():
    return {k: v for k, v in os.environ.items() if not k.startswith(
        ("PYTHON", "Y700_", "ASAN_", "LSAN_", "UBSAN_", "DYLD_"))}


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("output", type=Path, help="new report directory outside the checkout")
    parser.add_argument("--base", default=inventory.BASE, help="ancestor for the touched-test report")
    args = parser.parse_args()
    dest = args.output.resolve()
    if not __debug__ or sys.version_info < (3, 11) or ROOT in dest.parents:
        parser.error("use Python 3.11+ with assertions and a separate report directory")
    dest.mkdir(parents=True)
    report = {"kind": "host", "hardware_tested": False, "image_readback": False,
              "source": git("rev-parse", "HEAD"), "planned": [], "results": []}
    save(dest, report)
    if git("status", "--porcelain"):
        raise ValueError("commit changes first: the public suite tests a clean, exact SHA")
    meta = baseline()
    verify(meta, (ROOT/"README.md").read_text())
    source = (ROOT/"y700_ci/suites.toml").read_bytes()
    suites = tomllib.loads(source.decode())
    names, jobs = plan(suites)
    report["inventory"] = inventory.audit(ROOT, suites, args.base)
    # Prioritize affected suites once at HEAD. The complete public plan remains mandatory.
    affected = set(report["inventory"]["touched"])
    order = sorted(range(len(names)), key=lambda i: names[i] not in affected)
    names, jobs = [names[i] for i in order], [jobs[i] for i in order]
    report.update(planned=names, manifest_sha256=hashlib.sha256(source).hexdigest(),
                  pins={k: meta[k] for k in SOURCES}, baseline=meta["stable_source"],
                  python=sys.version, platform=platform.platform(),
                  clang=sp.check_output(["clang++", "--version"], text=True).splitlines()[0],
                  swift=sp.check_output(["xcrun", "swiftc", "--version"], text=True, stderr=sp.STDOUT).strip(),
                  sanitizers="upstream ASan+UBSan; integrated scripts use their own flags; "
                             "gpu-device disables leak detection")
    save(dest, report)
    with tempfile.TemporaryDirectory(prefix="tm03-public-") as folder:
        tmp = Path(folder).resolve()
        tree = checkout(tmp, "board", report["source"])
        for key, (name, repo) in SOURCES.items():
            checkout(tmp, name, meta[key], repo)
        report["scheduler_inputs"] = comparison.prepare(tmp, meta["upstream"])
        report["tm100_inputs"] = tm100.prepare(tmp)
        up = tmp/SOURCES["upstream"][0]
        recipes = tomllib.loads((up/"tests/host-tests.toml").read_text())["test"]
        env = child_environment()
        env["TM100_REPORT"] = str(dest/"tm100-suites")
        tools = tmp/"bin"
        tools.mkdir()
        # A symlink outside an active venv loses its pyvenv.cfg and installed packages.
        python = tools/"python3"
        python.write_text(f'#!/bin/sh\nexec {shlex.quote(sys.executable)} "$@"\n')
        python.chmod(0o700)
        env.update(PATH=str(tools)+os.pathsep+env["PATH"], PYTHONDONTWRITEBYTECODE="1",
                   CLANG_MODULE_CACHE_PATH=str(tmp/"modules"), UBSAN_OPTIONS="halt_on_error=1",
                   ASAN_OPTIONS="halt_on_error=1")
        for label, (group, name, script) in zip(names, jobs, strict=True):
            with tempfile.TemporaryDirectory(dir=tmp) as scratch:
                recipe = None
                if group == "upstream":
                    found = [t for t in recipes if t["name"] == name]
                    if len(found) == 1:
                        recipe = found[0]
                log = dest/(label+".log")
                start = time.monotonic()
                row = exercise(label, up if group == "upstream" else tree, Path(scratch),
                               dict(env, OUT=scratch), log, recipe=recipe, script=script,
                               timeout={"tm100.aggregate": 1800, "tm100.reference": 720}.get(label, 180))
                row["seconds"] = round(time.monotonic()-start, 2)
                report["results"].append(row)
                save(dest, report)
                print(label, row["compile"], row["run"], flush=True)
                if not passed(row) and log.exists():
                    print(log.read_text(errors="replace")[-1800:], flush=True)
    print(report["passed"], "/", len(names), report["status"], dest/"report.json")
    return 0 if complete(names, report["results"]) else 1


if __name__ == "__main__":
    sys.exit(main())
