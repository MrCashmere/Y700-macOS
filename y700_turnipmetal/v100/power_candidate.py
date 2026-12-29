# SPDX-License-Identifier: LicenseRef-MITNC-1.0
"""Stage the FC dual-port observer and exercise its real published reserve decisions."""
import os
from pathlib import Path
import shutil
import subprocess
import sys

HERE = Path(__file__).resolve().parent
ROOT = HERE.parents[1]
DUAL = ROOT / 'y700_dual'
sys.path[:0] = [str(HERE.parent), str(DUAL)]
import board
import dock_sleep
import power_telemetry


def stage(out):
    # Keep the same board-specific GLINK codec, charge flags and emergency
    # notifier as the paired direct telemetry path. No PBM writes are added.
    owner = board.stage_supply(out)
    (out / 'ErhaiPower.cpp').write_text(dock_sleep.power_source(owner, idle=True))
    power_telemetry.direct(out)
    power_telemetry.bounded(out)
    for name in ('DataView.h', 'PanReconnect.h', 'Y700Pan.h'):
        shutil.copyfile(DUAL / name, out / name)
    for name in ('DockInputs.h', 'DockIdle.inc', 'DockRoute.h', 'UsbDecision.inc', 'UsbPublish.inc', 'UsbRoute.h'):
        shutil.copyfile(HERE.parent / name, out / name)


def exercise(source, out):
    out.mkdir()
    flags = ['-O1', '-Wall', '-Wextra', '-Werror', '-fsanitize=address,undefined',
             '-fno-sanitize-recover=all']
    for path in (source, board.power / 'protocol', board.power, board.power / 'Sm8750Power'):
        flags.extend(['-I', path])
    obj = out / 'codec.o'
    subprocess.run([os.getenv('CC', 'cc'), '-std=c11', *flags,
                    '-c', source / 'BatteryBattmgr.c', '-o', obj], check=True)
    subprocess.run([os.getenv('CXX', 'c++'), '-std=c++17', *flags,
                    '-I', power_telemetry.host_fixture(out), DUAL / 'test_power_telemetry.cpp',
                    obj, '-o', out / 'battery'], check=True)
    subprocess.run([out / 'battery'], check=True)
