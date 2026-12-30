# SPDX-License-Identifier: LicenseRef-MITNC-1.1
"""Twelve genuine portable OSK policy composition/sequence contracts, no IOKit/device I/O."""
import json
import os
from pathlib import Path
import subprocess

SOURCE = "y700-macos/userland/osk/OskPolicy.h"
# Each step: observed cover state, reported OSK visibility, reported Switch Control,
# synthetic inventory aliases, independent expected classified aliases, decision, reason.
# Optional final tuple (instance, reset) switches or resets an isolated policy.
CASES = {
    339: ("USB/BLE two-keyboard removal respects manual OSK until last keyboard goes",
          [(0, 0, 0, "ub", "ub", "none", "startup-already-hidden"),
           (0, 1, 0, "ub", "ub", "none", "unchanged"),
           (0, 1, 0, "b", "b", "none", "unchanged"),
           (0, 1, 0, "-", "", "none", "already-shown"),
           (0, 0, 0, "-", "", "show", "closed-without-keyboard")]),
    340: ("Composite consumer, mouse, digitizer and virtual inventory cannot mask real USB removal",
          [(0, 1, 0, "cmpvi", "", "none", "startup-already-shown"),
           (0, 1, 0, "cmpviu", "u", "hide", "keyboard-present"),
           (0, 0, 0, "mpviu", "u", "none", "unchanged"),
           (0, 0, 0, "mpvi", "", "show", "keyboard-removed"),
           (0, 1, 0, "cmpvi", "", "none", "unchanged")]),
    341: ("Cover serial HID lingers during Bluetooth reconnect; only actual coverage counts",
          [(1, 0, 0, "r", "", "none", "startup-already-hidden"),
           (1, 1, 0, "rq", "q", "none", "unchanged"),
           (0, 1, 0, "rq", "q", "none", "unchanged"),
           (0, 0, 0, "r", "", "show", "keyboard-removed"),
           (0, 1, 0, "q", "q", "hide", "keyboard-present")]),
    342: ("Matching only one cover ID does not exclude unrelated physical Serial keyboards",
          [(0, 1, 0, "r", "", "none", "startup-already-shown"),
           (0, 1, 0, "rs", "s", "hide", "keyboard-present"),
           (0, 0, 0, "rst", "st", "none", "unchanged"),
           (0, 0, 0, "rt", "t", "none", "unchanged"),
           (0, 0, 0, "r", "", "show", "keyboard-removed")]),
    343: ("Unknown transport with keyboard primary usage still counts, missing primary usage does not",
          [(0, 1, 0, "z", "", "none", "startup-already-shown"),
           (0, 1, 0, "zn", "n", "hide", "keyboard-present"),
           (0, 0, 0, "znv", "n", "none", "unchanged"),
           (0, 0, 0, "zv", "", "show", "keyboard-removed")]),
    344: ("Last physical keyboard leaves during Switch Control; disabling it reconciles missing OSK",
          [(0, 0, 0, "u", "u", "none", "startup-already-hidden"),
           (0, 0, 1, "u", "u", "none", "unchanged"),
           (0, 0, 1, "m", "", "none", "switch-control-active"),
           (0, 0, 1, "m", "", "none", "unchanged"),
           (0, 0, 0, "m", "", "show", "closed-without-keyboard"),
           (0, 1, 0, "m", "", "none", "unchanged")]),
    345: ("Switch Control absorbs keyboard arrival; disabling it does not hide a manually visible OSK",
          [(0, 1, 0, "-", "", "none", "startup-already-shown"),
           (0, 1, 1, "u", "u", "none", "switch-control-active"),
           (0, 1, 0, "u", "u", "none", "unchanged"),
           (0, 1, 0, "-", "", "none", "already-shown"),
           (0, 1, 0, "b", "b", "hide", "keyboard-present")]),
    346: ("Switch Control can interrupt a pending auto-show; retry resumes only when it releases control",
          [(0, 0, 0, "m", "", "show", "startup-no-keyboard"),
           (0, 0, 1, "m", "", "none", "unchanged"),
           (0, 1, 1, "m", "", "none", "unchanged"),
           (0, 0, 1, "m", "", "none", "unchanged"),
           (0, 0, 0, "m", "", "show", "closed-without-keyboard")]),
    347: ("If requested hide has not reached the observed OSK, unchanged inventory must preserve manual ownership",
          [(0, 1, 0, "-", "", "none", "startup-already-shown"),
           (0, 1, 0, "u", "u", "hide", "keyboard-present"),
           (0, 1, 0, "u", "u", "none", "unchanged"),
           (0, 1, 0, "ub", "ub", "none", "unchanged"),
           (0, 1, 0, "-", "", "none", "already-shown"),
           (1, 1, 0, "r", "", "hide", "keyboard-present")]),
    348: ("Coalesced cover-to-USB handoff versus a real gap; only the observed disappearance generates show",
          [(1, 0, 0, "r", "", "none", "startup-already-hidden"),
           (0, 0, 0, "ru", "u", "none", "unchanged"),
           (1, 0, 0, "r", "", "none", "unchanged"),
           (0, 0, 0, "r", "", "show", "keyboard-removed"),
           (0, 1, 0, "b", "b", "hide", "keyboard-present")]),
    349: ("Already-open removal and already-hidden arrival are idempotent despite changing reason",
          [(0, 0, 0, "u", "u", "none", "startup-already-hidden"),
           (0, 1, 0, "u", "u", "none", "unchanged"),
           (0, 1, 0, "-", "", "none", "already-shown"),
           (0, 0, 0, "b", "b", "none", "already-hidden"),
           (0, 0, 0, "-", "", "show", "keyboard-removed")]),
    350: ("Two independent policy objects retain different histories; reset one does not perturb the other",
          [(0, 1, 0, "u", "u", "hide", "startup-keyboard-present", (0, 0)),
           (0, 0, 0, "-", "", "show", "startup-no-keyboard", (1, 0)),
           (0, 1, 0, "u", "u", "none", "unchanged", (0, 0)),
           (0, 0, 0, "b", "b", "none", "already-hidden", (1, 0)),
           (0, 1, 0, "u", "u", "hide", "startup-keyboard-present", (0, 1)),
           (0, 0, 0, "-", "", "show", "keyboard-removed", (1, 0))]),
}


def run(ctx):
    out = Path(ctx.out)
    out.mkdir(parents=True, exist_ok=True)
    root = Path(ctx.root)
    binary = out / "osk-probe"
    log = out / "osk.log"
    argv = [
        os.environ.get("CXX", "c++"), "-std=c++17", "-O1", "-g", "-Wall", "-Wextra",
        "-Werror", "-fsanitize=undefined", "-fno-sanitize-recover=all", "-I",
        str(root / Path(SOURCE).parent), str(Path(__file__).resolve().with_name("osk_probe.cpp")),
        "-o", str(binary),
    ]
    with log.open("w", encoding="utf-8") as f:
        ver = subprocess.run([argv[0], "--version"], text=True, capture_output=True, check=True, timeout=30)
        f.write(ver.stdout + ver.stderr + "$ " + json.dumps(argv) + "\n")
        cc = subprocess.run(argv, capture_output=True, text=True, timeout=90)
        f.write(cc.stdout + cc.stderr)
        cc.check_returncode()
        if list(CASES) != list(range(339, 351)):
            raise AssertionError("wrong OSK round inventory")
        for rid, (title, steps) in CASES.items():
            input_lines = []
            expected = []
            for step in steps:
                cover, enabled, sw, devices, keyboard_ids, action, reason = step[:7]
                inst, reset = step[7] if len(step) == 8 else (0, 0)
                input_lines.append(" ".join(map(str, (inst, reset, cover, enabled, sw, devices))))
                has_keyboard = int(bool(cover or keyboard_ids))
                expected.append({
                    "classified": keyboard_ids, "action": action, "has_keyboard": has_keyboard,
                    "reason": reason, "state": [1, cover, len(keyboard_ids), has_keyboard],
                })
            inp = "\n".join(input_lines) + "\n"
            env = dict(os.environ, UBSAN_OPTIONS="halt_on_error=1:print_stacktrace=1")
            cp = subprocess.run([str(binary)], input=inp, text=True, capture_output=True, env=env, timeout=20)
            f.write(f"R{rid}: {title}\nINPUT:\n{inp}OUTPUT:\n{cp.stdout}STDERR:\n{cp.stderr}")
            f.flush()
            cp.check_returncode()
            if cp.stderr:
                raise AssertionError(f"unexpected OSK probe stderr at R{rid}")
            actual = [json.loads(line) for line in cp.stdout.splitlines()]
            f.write("EXPECTED:\n" + json.dumps(expected, sort_keys=True, ensure_ascii=False) + "\n")
            ctx.row(rid, title, SOURCE, actual, expected)
