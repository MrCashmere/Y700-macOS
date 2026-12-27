# SPDX-License-Identifier: BSD-2-Clause-Patent
"""Select the local elden checkout and bind the staged inputs to the CI manifest."""
import hashlib
import os
from pathlib import Path
import subprocess as sp
import tomllib

ROOT = Path(__file__).resolve().parents[1]
FOLDER = "chenyuhao0628-legion-y700"
BOARD = "boards/elden/board.toml"
GOP = "boards/elden/gop.toml"


def source():
    if "Y700_ELDEN_SOURCE" not in os.environ:
        return ROOT.parent/FOLDER
    path = Path(os.environ["Y700_ELDEN_SOURCE"])
    if not path.is_absolute() or not path.is_dir():
        raise ValueError("Y700_ELDEN_SOURCE must name an existing absolute directory")
    return path


def manifest():
    pins = tomllib.loads((ROOT/"y700_ci/baseline.toml").read_text())
    if pins.get("board") != "TB322FC":
        raise ValueError("expected TB322FC board inputs")
    return pins


def snapshot(root, pins, names):
    if root.is_symlink():
        raise ValueError("indirect elden checkout")
    root = root.resolve()
    head = sp.check_output(["git", "-C", root, "rev-parse", "HEAD"], text=True).strip()
    if head != pins["elden"]:
        raise ValueError("unexpected elden checkout, expected " + pins["elden"])
    files = {}
    for name in names:
        path = Path(name)
        if (name not in pins["elden_inputs"] or path.is_absolute() or ".." in path.parts
                or path.as_posix() != name or "\\" in name or name.casefold() in files):
            raise ValueError("invalid elden input name: " + name)
        file = root
        for part in path.parts:
            if not file.is_dir() or part not in os.listdir(file) or (file/part).is_symlink():
                raise ValueError("missing or indirect elden input: " + name)
            file /= part
        if not file.is_file() or file.stat().st_nlink != 1:
            raise ValueError("invalid elden input: " + name)
        data = file.read_bytes()
        if hashlib.sha256(data).hexdigest() != pins["elden_inputs"][name]:
            raise ValueError("unexpected elden input: " + name)
        files[name.casefold()] = data
    return tuple(files.values())


def read(name):
    data, = snapshot(source(), manifest(), [name])
    return data


def panel(out):
    # Both files feed the same header. Check the two-link geometry before
    # exposing either file to the generator, which doubles horizontal timings.
    board, gop = snapshot(source(), manifest(), [BOARD, GOP])
    panel = tomllib.loads(board.decode())["display"]["panel"]
    geometry = tomllib.loads(gop.decode())["arm-io"]["gop-display"]["u32"]
    dsc = panel["dsc"]
    width, height = panel["active"]
    link_width = dsc["slices_per_link"]*dsc["slice"][0]
    if (link_width <= 0 or width != 2*link_width or ("links" in panel and panel["links"] != 2)
            or (width, height) != (geometry["framebuffer-width"], geometry["framebuffer-height"])):
        raise ValueError("inconsistent TB322FC dual-link panel and GOP")
    path = out/"board.toml"
    path.write_bytes(board)
    path.with_name("gop.toml").write_bytes(gop)
    return path
