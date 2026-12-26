#!/usr/bin/env python3
# SPDX-License-Identifier: LicenseRef-MITNC-1.0
"""Prepare an isolated downstream tree and a KC manifest for the Elden camera."""
import argparse
import json
from pathlib import Path
import shutil
import subprocess

HERE = Path(__file__).resolve().parent
REPO = HERE.parent / "y700-macos"


def stage(out, calibrated=False):
    out.mkdir(parents=True, exist_ok=True)
    tree = out / "src"
    tree.mkdir()  # Refuse to patch an existing tree or a symlink.
    for path in ("drivers/soc/camera", "userland/camera", "userland/camera-extension"):
        shutil.copytree(REPO / path, tree / path)
    (tree / "tools").mkdir()
    for path in ("tools/project_identity.py", "VERSION"):
        shutil.copyfile(REPO / path, tree / path)
    cam = tree / "drivers/soc/camera"
    for name in ("EldenSensor.h", "EldenTables.h", "EldenFocus.h", "ErhaiCameraBoard.h"):
        shutil.copyfile(HERE / name, cam / name)
    subprocess.run(["patch", "-s", "-p1", "-F0", "-i", str(HERE / "elden.patch")], cwd=tree, check=True)
    if calibrated:
        candidate = HERE / "calibrated"
        for header in candidate.glob("*.h"):
            shutil.copyfile(header, cam / header.name)
        shutil.copyfile(REPO/"drivers/common/include/TouchRotation.h", cam/"TouchRotation.h")
        subprocess.run(["patch", "-s", "-p1", "-F0", "-i", str(candidate / "stream.patch")],
                       cwd=tree, check=True)
    spec = json.loads((cam / "Sm8750Camera.json").read_text())
    spec["libraries"]["org.erhai.driver.Backlight"] = "1.0.0"
    prefix = "/build/native-kexts/Sm8750Camera/"
    spec["objects"] = prefix + "objects.json"
    dst = out / "native-kexts/Sm8750Camera"
    dst.mkdir(parents=True, exist_ok=True)
    for directory in (dst, dst.parent):
        (directory / "Sm8750Camera.json").write_text(json.dumps(spec, indent=2) + "\n")
    (dst / "objects.json").write_text(json.dumps(
        [prefix + "Sm8750Camera.o", prefix + "NativeKextGlue.o"], indent=2) + "\n")


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("out", type=Path)
    parser.add_argument("--calibrated", action="store_true")
    args = parser.parse_args()
    stage(args.out.resolve(), args.calibrated)
