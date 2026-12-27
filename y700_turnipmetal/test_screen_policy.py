# SPDX-License-Identifier: LicenseRef-MITNC-1.0
"""Link the two TM03 copy workers against the pinned GPU's frame entry."""
from pathlib import Path
import shutil
import subprocess as sp
import tempfile

import lab


def test(out):
    if not __debug__:
        raise RuntimeError("assertions required")
    lab.require_upstream()
    soc = lab.UP / "drivers/soc"
    gpu = soc / "gpu" / lab.GPU
    src = (gpu / "board" / (lab.GPU + ".cpp")).read_text()
    start = src.index('extern "C" int sm8750_gpu_frame_wait(GpuFrame *frame)\n{')
    end = src.index("IOReturn " + lab.GPU + "::callPlatformFunction", start)
    enc = (soc / "video/vt/Sm8750VideoVTEncHost.cpp").read_text()
    hold, = (line for line in enc.splitlines() if line.startswith("constexpr uint64_t kHoldReplyMs ="))
    timeline = (gpu / "core/GpuTimeline.h").read_text().splitlines()
    run, = (line for line in timeline if line.startswith("struct GpuRun {"))
    (out / "GpuRun.inc").write_text(timeline[0] + "\n" + run + "\n")
    (out / "GpuWait.inc").write_text(src.splitlines()[0] + "\n" + src[start:end] +
                                     "\n".join(enc.splitlines()[:2]) + "\n" + hold + "\n")
    shutil.copyfile(lab.HERE / "DpExtTm03.h", out / "DpExt.h")
    cmd = ["/usr/bin/clang++", "-std=c++20", "-Wall", "-Wextra", "-Werror", "-O1",
           "-fsanitize=address,undefined", "-fno-sanitize-recover=all", "-DY700_TM03",
           "-I", out, "-I", soc / "gpu", "-I", lab.UP / "drivers/common/include",
           "-I", lab.ROOT / "y700-macos/drivers/soc/display/NativeGopDisplay",
           lab.HERE / "test_screen_policy.cpp"]
    # build.sh compiles the GOP twice, then stage.py places both objects in the same module.
    sp.run([*cmd, "-DY700_TURNIP_DP", "-DNativeGopDisplay=Y700ExternalDisplay",
            "-c", "-o", out / "dp.o"], check=True)
    sp.run([*cmd, "-DY700_TURNIP_PANEL", out / "dp.o", "-o", out / "wait"], check=True)
    sp.run([out / "wait"], check=True, timeout=15)


if __name__ == "__main__":
    with tempfile.TemporaryDirectory() as folder:
        test(Path(folder))
