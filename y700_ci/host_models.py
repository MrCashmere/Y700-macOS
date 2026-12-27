# SPDX-License-Identifier: BSD-2-Clause-Patent
"""Additional tests on disposable copies of the public v0.15 tree, never the board build."""
import errno
import json
import os
from pathlib import Path
import runpy
import subprocess as sp
import sys
import tempfile
import tomllib
from unittest.mock import Mock

from evidence import ROOT, baseline, git

HERE = Path(__file__).resolve().parent
UP = ROOT.parent/"turnip-upstream-015"
FLAGS = ["-Wall", "-Wextra", "-Werror", "-O1", "-fsanitize=address,undefined", "-fno-sanitize-recover=all"]


def run(*args):
    sp.run(args, check=True)


def a830(out):
    gpu = Path("drivers/soc/gpu/Sm8750Gpu")
    kit = gpu/"kits/ArmSmmu4K"
    run("cc", "-std=c11", *FLAGS, "-I", kit, gpu/"board/tests/test_paged_boundaries.c",
        kit/"ArmSmmu4KPaged.c", "-o", out/"paged")
    run(out/"paged")
    # Use the release test fixture and independent pins, never the Y700's firmware.
    firmware = Path("firmware/vendor/erhai/Adreno830")
    files = {Path(item["path"]).name: dict(bytes=item["size"], sha256=item["sha256"])
             for item in tomllib.loads(Path("pins/vendor-firmware.lock.toml").read_text())["file"]
             if item["path"].startswith("Adreno830/gen80000_")}
    if len(files) != 4:
        raise ValueError("incomplete Adreno830 host fixtures")
    # NativeAdrenoFirmware.cpp pins PKX110, the release provides Erhai. Only the ZAP differs.
    zap = files.pop("gen80000_zap.mbn")
    pins = out/"test-pins.json"
    pins.write_text(json.dumps(dict(firmware=dict(files=files))))
    run(sys.executable, "-B", gpu/"adreno830/tests/run-host-tests.py", "--macos", "--out", out,
        "--firmware", firmware, "--pins", pins, "test_a830cp", "test_a830cxgate", "test_a830gmu",
        "test_a830gmufw", "test_a830hfi", "test_a830irq", "test_a830powerstate", "test_a830smmu",
        "test_a830votes", "test_hwinit", "test_pwrup", "test_sha256")
    run(out/"test_sha256", firmware/"gen80000_zap.mbn", zap["sha256"], "reject-board-zap")


def sensors(out):
    root = Path("drivers/soc/sensors")
    run(sys.executable, "-B", root/"Sm8750Rotate/tests/run-host-tests.py", "--only", "c")
    run(sys.executable, "-B", root/"Sm8750Sensors/tests/run-host-tests.py")


def portable(out):
    recipes = tomllib.loads(Path("tests/host-tests.toml").read_text())["test"]
    for name in ("audio-output-volume", "bench-frame-trace"):
        script, = [item["run"] for item in recipes if item["name"] == name]
        run("bash", "-euo", "pipefail", "-c", script)
    wifi = Path("drivers/soc/wifi/Sm8750Wifi")
    run(sys.executable, "-B", wifi.parent/"board-header.py", "boards/erhai/board.toml", out/"ErhaiWifiBoard.h")
    for test in ("iouc_host", "wifi_host"):
        run("c++", "-std=c++20", *FLAGS, "-pthread", "-I", out, "-I", wifi, "-I", wifi.parent/"include",
            "-Idrivers/common/include", wifi/"tests"/(test+".cpp"), "-o", out/test)
        run(out/test)
    # Exercise the actual shutdown method deterministically, including on hosts without BSD sockets.
    proxy = runpy.run_path("tests/installer/test_network.py")["Proxy"]
    for error in (None, errno.ENOTCONN, errno.EBADF):
        listener = Mock()
        if error:
            listener.socket.shutdown.side_effect = OSError(error, os.strerror(error))
        try:
            proxy.stop(listener)
        except OSError as exc:
            if error != errno.EBADF or exc.errno != error:
                raise
        else:
            if error == errno.EBADF:
                raise AssertionError("shutdown error swallowed")
            listener.socket.close.assert_called_once_with()
            listener.join.assert_called_once_with()
    run(sys.executable, "-B", "tests/build/test_prebuilt.py", "PrebuiltTests.test_pack_verify_and_hydrate_roundtrip")


if __name__ == "__main__":
    name, = sys.argv[1:]
    model = {"a830": a830, "sensors": sensors, "portable": portable}[name]
    revision = baseline()["upstream"]
    if git("rev-parse", "HEAD", root=UP) != revision or git("status", "--porcelain", root=UP):
        raise ValueError("expected clean pinned v0.15 checkout")
    with tempfile.TemporaryDirectory() as folder:
        out = Path(folder).resolve()
        src = out/"tree"
        run("git", "clone", "-q", "--no-hardlinks", "--no-checkout", UP, src)
        git("checkout", "-q", "--detach", revision, root=src)
        os.chdir(src)
        os.environ["OUT"] = str(out)
        run("git", "apply", "--whitespace=error", HERE/f"host-{name}.patch")
        model(out)
        os.chdir(ROOT)
