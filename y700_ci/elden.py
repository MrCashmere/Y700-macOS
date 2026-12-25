# SPDX-License-Identifier: BSD-2-Clause-Patent
"""Select the local elden checkout and bind the staged inputs to the CI manifest."""
import hashlib
import os
from pathlib import Path
import subprocess as sp
import tomllib

ROOT = Path(__file__).resolve().parents[1]
FOLDER = "chenyuhao0628-legion-y700"


def source():
    if "Y700_ELDEN_SOURCE" not in os.environ:
        return ROOT.parent/FOLDER
    path = Path(os.environ["Y700_ELDEN_SOURCE"])
    if not path.is_absolute() or not path.is_dir():
        raise ValueError("Y700_ELDEN_SOURCE must name an existing absolute directory")
    return path


def read(name):
    pins = tomllib.loads((ROOT/"y700_ci/baseline.toml").read_text())
    root = source()
    head = sp.check_output(["git", "-C", root, "rev-parse", "HEAD"], text=True).strip()
    if head != pins["elden"]:
        raise ValueError("unexpected elden checkout, expected " + pins["elden"])
    expected = pins["elden_inputs"][name]
    data = (root/name).read_bytes()
    if hashlib.sha256(data).hexdigest() != expected:
        raise ValueError("unexpected elden input: " + name)
    return data


def panel(out):
    # The header generator reopens both files by name. Give it the verified bytes.
    board = read("boards/elden/board.toml")
    gop = read("boards/elden/gop.toml")
    path = out/"board.toml"
    path.write_bytes(board)
    path.with_name("gop.toml").write_bytes(gop)
    return path
