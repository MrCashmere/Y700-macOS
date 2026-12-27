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
    (out/"ps_turn.inc").write_text(body + function(src, "void psTurn()"))
    sp.run([sys.executable, "-B", WIFI/"board-header.py", TREE/"boards/erhai/board.toml",
            out/"ErhaiWifiBoard.h"], check=True)
    sp.run(["clang++", "-std=c++20", "-Wall", "-Wextra", "-Werror", "-O1",
            "-fsanitize=address,undefined", "-fno-sanitize-recover=all",
            "-I", out, "-I", DRIVER, "-I", WIFI/"include", HERE/"test_dtim.cpp", "-o", out/"ps"], check=True)
    sp.run([out/"ps"], check=True)


if __name__ == "__main__":
    with tempfile.TemporaryDirectory() as tmp:
        exercise(Path(tmp))
