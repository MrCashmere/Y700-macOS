# SPDX-License-Identifier: GPL-2.0-only
"""Exercise the live TurnipMetal DP bridge without IOKit or private framebuffer inputs."""
import os
from pathlib import Path
import subprocess as sp
import sys
import tempfile

HERE = Path(__file__).resolve().parent
ROOT = HERE.parent
USB = ROOT / 'y700_usb3'
TM = ROOT / 'y700_turnipmetal'
DRIVERS = ROOT / 'y700-macos/drivers'
sys.path.insert(0, str(TM))
import display
import external


def test(work):
    dp = work / 'drivers/soc/dp'
    for script in (USB/'coexist/qhd240/dsc8/prepare.py', HERE/'live.py'):
        sp.run([sys.executable, '-B', script, work], check=True)
    # Only the bridge is compiled. The GOP transformation needs no IOSurface declarations here.
    gop = work / display.GOP
    gop.write_text(display.adapt(gop.read_text(), ''))
    external.prepare(work)
    sp.run([sys.executable, '-B', USB/'coexist/model.py', work], check=True)
    # The joint USB fixture normally replaces AUX, including the EDID transactions.
    # Put the actual controller code back and model only its registers.
    cpp = (dp/'Sm8750DpBridge.cpp').read_text()
    aux = cpp[cpp.index('inline uint32_t encodeDpAuxTrans'):cpp.index('} // namespace\n')]
    aux += cpp[cpp.index('DpAuxStatus DpBridge::auxRaw('):cpp.index('bool DpBridge::qmpPowerUp()')]
    model = work/'Model.inc'
    start = 'bool DpBridge::qmpPowerUp()'
    model.write_text(display.once(model.read_text(), start, aux + start))
    sp.run(['/usr/bin/clang++', '-std=c++20', '-O1', '-Wall', '-Wextra', '-Werror',
            '-fsanitize=address,undefined', '-fno-sanitize-recover=all', '-DY700_TURNIP_DP',
            '-I', dp, '-I', gop.parent, '-I', work, '-I', TM, '-I', USB/'coexist',
            '-I', USB/'dp_audio', '-I', DRIVERS/'common/include', '-I', DRIVERS/'soc/usb/Sm8750Dwc3',
            HERE/'test_dp_guard.cpp', '-o', work/'guard'], check=True)
    return sp.run([work/'guard'], timeout=30).returncode


if __name__ == '__main__':
    os.environ['Y700_TM03'] = '1'
    with tempfile.TemporaryDirectory(prefix='dpguard-') as tmp:
        sys.exit(test(Path(tmp)))
