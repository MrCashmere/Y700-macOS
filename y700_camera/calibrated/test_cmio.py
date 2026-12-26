# SPDX-License-Identifier: BSD-2-Clause-Patent
"""Use the staged Objective-C capture/teardown methods, not a model of their control flow."""
from pathlib import Path
import subprocess as sp
import sys

HERE = Path(__file__).resolve().parent


def run(out):
    src = out/'src/userland/camera-extension'
    cam = out/'src/drivers/soc/camera'
    unit = (src/'ErhaiCameraExtension.m').read_text()
    start = unit.index('- (BOOL)isActiveGeneration:')
    (out/'CaptureMethods.inc').write_text(unit[start:unit.index('\n@end',start)])
    (out/'CameraIncludes.inc').write_text(unit[unit.index('#include "EldenCapture.h"'):unit.index('static os_log_t gLog')])
    rotate = HERE.parents[1]/'y700-macos/drivers/soc/sensors/Sm8750Rotate'
    agent = (rotate/'daemon/sm8750-rotated.m').read_text()
    angles = (rotate/'AutoRotate.c').read_text()
    start = angles.index('int par_valid_degrees(')
    send = agent.index('static int pushTouch(')
    (out/'Publisher.inc').write_text(angles[start:angles.index('\n}',start)+2]+'\n'+
        agent[agent.index('static CGDirectDisplayID gDisplayOverride;'):agent.index('static int onConsole(')]+
        agent[send:agent.index('\n}',send)+2]+'\n')
    binary = out/'test_cmio'
    sp.run(['/usr/bin/clang','-fobjc-arc','-fblocks','-Wall','-Wextra','-Werror','-O1',
            '-fsanitize=address,undefined','-fno-sanitize-recover=all',
            '-I',out,'-I',src,'-I',cam,HERE/'test_cmio.m',
            '-framework','Foundation','-framework','CoreVideo','-framework','CoreMedia',
            '-o',binary],check=True)
    imports = sp.check_output(['/usr/bin/nm','-uj',binary],text=True).split()
    assert not any(n.startswith(('_IOService','_IOConnect','_IORegistry','_CMIO','_CGDisplay','_CGGetOnline')) for n in imports)
    sp.run([binary],check=True,timeout=30)


if __name__=='__main__':
    run(Path(sys.argv[1]).resolve())
