# SPDX-License-Identifier: BSD-2-Clause-Patent
"""Compare the legacy register model with the staged panel worker."""
from pathlib import Path
import os
import subprocess as sp
import tempfile
import shutil

import display
from display import HERE
from y700_powerkit import cold


def test(out, *, prepared=None, test_source=None):
    os.environ["Y700_TM03"] = "1"
    if prepared is None:
        cold.prepare(out)
    else:
        shutil.copytree(prepared, out)
    dpu = cold.DPU
    source = (out/"DpuSlices.cpp").read_text()
    start = source.index("void nightShiftUpdateLocked(bool replay, const char *why)\n{")
    (out/"NightShiftWorker.inc").write_text(source[start:source.index("void nightShiftUpdate(bool replay", start)])
    call = source.index('    if (!gA.panel && gA.nightShift)')
    gate = source.rindex("  if (", 0, source.rindex("    IOLockLock(gLock);", 0, call))
    end = source.index("    } else if (!gS.panelGate.admit", call)
    (out/"ColorNotify.inc").write_text(source[gate:end] + "    }\n    IOLockUnlock(gLock);\n    return true;\n  }\n")
    start = source.index("    if (gA.nightShift) {\n      if (want >= 0)")
    (out/"ColorWake.inc").write_text(source[start:source.index("      if (nightMatrices !=", start)] + "    }\n")
    panel = display.panel(display.adapt((display.ROOT/"y700-macos"/display.GOP).read_text(), ""))
    start = panel.index("void NativeGopDisplay::setPanelPower(")
    (out/"PanelPower.inc").write_text(panel[start:panel.index("\n}\n", start)+3])
    for name, src, paths in (("power", HERE/"test_panel_power.cpp", [out]),
                             ("legacy", dpu/"tests/dpu_pcc_host.cpp", [dpu, out]),
                             ("direct", test_source or HERE/"test_color.cpp", [out, dpu])):
        sp.run([os.environ.get('Y700_HOST_CXX','/usr/bin/clang++'), "-std=c++20", "-Wall", "-Wextra", "-Werror",
                "-fsanitize=address,undefined", "-fno-sanitize-recover=all",
                *["-I"+str(p) for p in [*paths, dpu/"tests"]], src, "-o", out/name], check=True)
        sp.run([out/name], check=True)


def frames(work):
    """Use the external personality the DP preparation actually generated."""
    import json
    base = display.ROOT/"y700-macos/drivers/soc/display/gop/NativeGopDisplay.json"
    internal, external = [json.loads(p.read_text()) for p in (base, work/"Y700ExternalDisplay.json")]
    assert internal["vtable"]["base"] == external["vtable"]["base"]
    panel = internal["personalities"]["NativeGopDisplay"]
    port = external["personalities"]["Y700ExternalDisplay"]
    assert not panel.get("NativeGopDisplayRole") and port["NativeGopDisplayRole"] == "y700-dp-ext"
    for descriptor, personality in ((internal, panel), (external, port)):
        assert descriptor["vtable"]["class"] == personality["IOClass"]
    exe = work/"panel_frames"
    sp.run([os.environ.get('Y700_HOST_CC','/usr/bin/clang'), "-std=c11", "-O1", "-Wall", "-Wextra", "-Werror",
            "-fsanitize=address,undefined", "-fno-sanitize-recover=all", "-pthread", HERE/"test_panel_frames.c",
            "-framework", "CoreFoundation", "-framework", "CoreGraphics", "-framework", "IOKit", "-o", exe], check=True)
    sp.run([exe, panel["IOClass"], port["IOClass"], internal["vtable"]["base"]], check=True)


if __name__ == "__main__":
    with tempfile.TemporaryDirectory() as folder:
        test(Path(folder)/"panel")
