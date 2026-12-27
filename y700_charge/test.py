# SPDX-License-Identifier: BSD-2-Clause-Patent
"""Replay TB322FC power control and compile the isolated kernel objects without devices."""
from pathlib import Path
from unittest.mock import patch
import os
import shutil
import subprocess as sp
import sys
import tempfile

ROOT = Path(__file__).resolve().parents[1]
os.environ['PATH'] = str(ROOT.parent/'bin')+os.pathsep+os.environ['PATH']
sys.path[:0] = [str(ROOT),str(ROOT/'y700_dual'),str(ROOT/'y700_peripherals'),str(ROOT/'y700_turnipmetal')]
from y700_charge import build
import board
import dock_sleep
import power_telemetry


def run(w):
    with patch.object(board,'kernel',side_effect=StopIteration):
        try:
            board.supply(w,w,None,[])
        except StopIteration:
            pass
    p = w/'ErhaiPower.cpp'
    p.write_text(dock_sleep.power_source(p.read_text()))
    if '--kernel' in sys.argv:
        k = w/'native-kexts'
        src = ROOT.parent/'work/native-kexts/ErhaiPower'
        shutil.copytree(src,k/'ErhaiPower')
        power_telemetry.install(w,k)
        build.install(w,k)
        power_telemetry.install_updates(w,k)
        build.verify(b''.join(p.read_bytes() for p in (k/'ErhaiPower').glob('*.o')), object_test=True)
    else:
        power_telemetry.direct(w)
        build.prepare(w)
        power_telemetry.bounded(w)
    opts = ['-O1','-fsanitize=address,undefined','-fno-sanitize-recover=all','-Wall','-Wextra','-Werror',
            *build.flags(w)]
    sp.run(['/usr/bin/clang','-std=c11',*opts,'-c',w/'BatteryBattmgr.c','-o',w/'codec.o'],check=True)
    for name in ('upstream_tests','test_board'):
        sp.run(['/usr/bin/clang++','-std=c++17',*opts,build.HERE/(name+'.cpp'),w/'codec.o','-o',w/name],check=True)
        sp.run([w/name],check=True)
    # Also exercise the IOPMPowerSource, reserve and mixed port tests against
    # the extended PbmState layout, not only the default read-only codec.
    replay = (build.DUAL/'test_power_telemetry.cpp').read_text()
    replay = build.once(replay, 'op==0x34);','op==0x34 || op==PBM_OP_LENOVO_GET);')
    replay = build.once(replay, '|| id<=21);', '|| id<=21 || (id>=24 && id<=26));')
    (w/'telemetry.cpp').write_text(replay)
    sp.run(['/usr/bin/clang++','-std=c++17',*opts,'-I',power_telemetry.host_fixture(w),
            w/'telemetry.cpp',w/'codec.o','-o',w/'telemetry'],check=True)
    sp.run([w/'telemetry'],check=True)


if __name__ == '__main__':
    with tempfile.TemporaryDirectory() as tmp:
        run(Path(tmp).resolve())
