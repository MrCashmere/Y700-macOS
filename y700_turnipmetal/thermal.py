# SPDX-License-Identifier: BSD-2-Clause-Patent
"""Stage the TB322FC thermal service after the original I comparison."""
import os
import re
import shutil
import struct
import subprocess as sp
import sys

from display import once
from y700_ci import elden, evidence

PATCH = 'patches/v0.15.0-elden/05-power-charge-thermal.patch'
MODULE = 'Sm8750Thermal'
TAG = b'Y7THERM1'
PORTS = (b'usb1-connector', b'usb1_con_therm_adc', b'usb2-connector', b'usb2_con_therm_adc')
PARAMETERS = (TAG + struct.pack('<13I', 85000,5000, 85000,5000, 110000,5000,125000,
                                 52000,4000, 56000,4000, 75000,0)
              + struct.pack('<16s20s6I', *PORTS[:2], 1,2,0x747,65535,340,200)
              + struct.pack('<16s20s6I', *PORTS[2:], 0,3,0x147,16384,1360,200))
OLD = (b'usb-connector', b'usb_con_therm_adc', b'battery-connector', b'batt_con_therm_adc')


def stage(out, upstream):
    d = out/'thermal'
    shutil.copytree(upstream/'drivers/soc/thermal', d)
    # Only the thermal board hunk of the pinned elden 05 patch.
    patch = elden.read(PATCH).split(b'diff --git ')
    board, = [s for s in patch if s.startswith(b'a/drivers/soc/thermal/ErhaiThermalBoard.h ')]
    sp.run(['git', 'apply', '--no-index', '-p4', '-'], input=b'diff --git '+board, cwd=d, check=True)
    toml = d/'board.toml'
    toml.write_bytes(elden.read('boards/elden/board.toml'))
    header = d/'ErhaiThermalConnectors.h'
    sp.run([sys.executable, '-B', d/'board-header.py', toml, header], check=True)
    header.write_text(once(header.read_text(), 'boards/erhai/', 'boards/elden/'))
    service = d/(MODULE+'.cpp')
    service.write_text(once(service.read_text(), 'using namespace sm8750thermal;',
                            '#include "ThermalAbi.h"\n#include "EldenThermal.h"\nusing namespace sm8750thermal;'))


def verify(data, archive=None):
    # Only a readback of the exact, previously published profile can carry
    # the old board. Never admit an old object into a new link or experiment.
    if archive and not (os.environ.get('Y700_TM03_PANEL_144') or os.environ.get('Y700_TOUCH_VARIANT')):
        profile, digest = archive
        if digest == evidence.baseline()['boot_sha256'][profile]:
            if TAG in data or any(p not in data for p in OLD) or any(p in data for p in PORTS):
                raise ValueError('unexpected historical thermal module')
            return
    if data.count(TAG) != 1 or PARAMETERS not in data:
        raise ValueError('wrong elden thermal trips or connector channels')
    service = data.replace(PARAMETERS, b'')
    if any(p not in service for p in PORTS) or any(p in service for p in OLD):
        raise ValueError('wrong thermal service connector strings')


def check_object(obj, original):
    from energy import abi
    if abi(original) != abi(obj):
        raise ValueError('thermal exports or authenticated targets changed')
    verify(obj.read_bytes())
    for path in (original, obj):
        code = sp.check_output(['llvm-objdump', '-dr', path], text=True)
        if not all(sym in code for sym in ('_ml_get_topology_info', '_cpu_broadcast_xcall_simple',
                                            '_sched_perfcontrol_inherit_recommendation_from_tg',
                                            '_sysctl_register_oid', '_sysctl_unregister_oid')):
            raise ValueError('incomplete thermal kernel interface')
        if code.count('ARM64_RELOC_BRANCH26\t_sched_perfcontrol_register_callbacks') != 2:
            raise ValueError('missing perfcontrol registration or removal')
        # The pinned arm64e image signs these two function types before
        # installing them in the v5 scheduler table.
        for name, context in (('contextSwitch',18958), ('stateUpdate',58517)):
            pattern = (rf'PAGEOFF12\t.*{name}E17perfcontrol_event[^\n]*\n\s*\w+: \w+\s+mov\s+x17, #{context}'
                       r'\s+\w+: \w+\s+pacia\s+x16, x17\b')
            if not re.search(pattern, code):
                raise ValueError('wrong perfcontrol callback type: '+name)
