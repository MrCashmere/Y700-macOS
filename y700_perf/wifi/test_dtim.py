# SPDX-License-Identifier: BSD-2-Clause-Patent
"""Capture the real driver turn without kernel headers or a live radio."""
from pathlib import Path
import subprocess as sp
import sys
import tempfile

from test import DRIVER, HERE, TREE, WIFI, function


def exercise(out):
    src = (DRIVER/"Sm8750Wifi.cpp").read_text()
    state = src.split("struct PsState {")
    if len(state) != 2 or state[1].count("PsState gPs;") != 1:
        raise ValueError("review the station power state")
    body = "struct PsState {" + state[1].split("PsState gPs;")[0] + "PsState gPs;\n"
    # Run the worker's actual feature gate, dispatch, and authorization test.
    # Only the unrelated RX callback block is omitted from the turn.
    turn = function(src, "bool level8Turn(uint64_t now)")
    rx = turn.index("  {\n    bool attached = false;")
    follow = turn.index("  level8Follow(now);\n  level8Requests(now);", rx)
    turn = turn[:rx] + turn[follow:]
    dispatch, = [line for line in src.splitlines() if line.strip().startswith("const bool txBlocked =") and "level8Turn(" in line]
    # End the fixture at the first TX stop, before network lock or port teardown.
    end = function(src, "void level8End(IOService *owner, uint64_t now)")
    stop = "    dpTxStop(gDp);"
    closing = end[end.index("{"):end.index(stop)+len(stop)] + "\n  }\n}\n"
    counters, = [line for line in src.splitlines() if line.startswith("constexpr uint64_t kCountersMs =")]
    dp, = [line for line in (DRIVER/"WifiDp.h").read_text().splitlines() if line.startswith("constexpr unsigned kDpRelRecords =")]
    (out/"ps_turn.inc").write_text(counters + "\n" + dp + "\n" + body + function(src, "void psTurn()") + turn +
        "static bool worker(uint64_t now) {\n" + dispatch + "\n  return txBlocked;\n}\n" +
        "static void endStation()\n" + closing)
    sp.run([sys.executable, "-B", WIFI/"board-header.py", TREE/"boards/erhai/board.toml",
            out/"ErhaiWifiBoard.h"], check=True)
    sp.run(["clang++", "-std=c++20", "-Wall", "-Wextra", "-Werror", "-O1",
            "-fsanitize=address,undefined", "-fno-sanitize-recover=all",
            "-I", out, "-I", DRIVER, "-I", WIFI/"include", HERE/"test_dtim.cpp", "-o", out/"ps"], check=True)
    sp.run([out/"ps"], check=True)


if __name__ == "__main__":
    with tempfile.TemporaryDirectory() as tmp:
        exercise(Path(tmp))
