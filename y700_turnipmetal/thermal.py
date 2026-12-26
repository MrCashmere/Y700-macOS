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
CONTROLS = {'thermal_smooth': 'thermalSmooth'}


def cooling(s):
    s = once(s, 'bool lowPower = false;', 'int thermalSmooth = 1;\nbool lowPower = false;')
    s = once(s, 'struct sysctl_oid *controls[]', '''CPU_CTL(thermal_smooth, &thermalSmooth, "0 stepwise, 1 damped cooling");
struct sysctl_oid *controls[]''')
    s = once(s, '&sysctl__kern_erhai_cpu_all_clusters};',
             '&sysctl__kern_erhai_cpu_all_clusters, &sysctl__kern_erhai_cpu_thermal_smooth};')
    s = once(s, '(arg1 == &allClusters && value > 1)', '((arg1 == &allClusters || arg1 == &thermalSmooth) && value > 1)')
    s = once(s, '    envelope::GpuVote gpuVote{};', '''    envelope::GpuVote gpuVote{};
    envelope::PressureFilter pressureFilter{};''')
    s = once(s, '    bool critical = false;', '''    zones.smoothDamped = __atomic_load_n(&thermalSmooth, __ATOMIC_RELAXED) != 0;
    zones.beginTick(nowMs);
    bool critical = false;''')
    s = once(s, '        const uint64_t critNow =', '        zones.endTick();\n        const uint64_t critNow =')
    s = once(s, '        readConnectors();\n    }', '        readConnectors();\n    }\n    zones.endTick();')
    s = once(s, '    __atomic_store_n(&sm8750_thermal_state, stateVal, __ATOMIC_RELEASE);\n', '')
    s = once(s, '    const int32_t stateVal =', '''    // The shared GPU policy reads the raw stage. Only OS reporting waits.
    __atomic_store_n(&sm8750_thermal_state, int32_t(stage), __ATOMIC_RELEASE);
    setProperty("thermal-raw-state", uint64_t(stage), 32);
    setProperty("thermal-smooth", zones.smoothDamped);
    const auto pub = pressureFilter.update(stage, speedLimitPct, zones.xo.anyPassiveReached(), zones.tickNowMs);
    stage = pub.stage;
    speedLimitPct = pub.speedLimitPct;
    const int32_t stateVal =''')
    return once(s, '    if (gpuVote.acceptedKhz) gpuCeiling(0);',
                '    if (gpuVote.acceptedKhz) gpuCeiling(0);\n    pressureFilter = {};')


def stage(out, upstream):
    d = out/'thermal'
    shutil.copytree(upstream/'drivers/soc/thermal', d)
    # Only the selected temperature paths of the pinned elden 05 patch.
    patch = elden.read(PATCH).split(b'diff --git ')
    for path in ('ErhaiThermalBoard.h', 'ThermalEnvelope.h', 'tests/pressure_filter.cpp'):
        part, = [s for s in patch if s.startswith(f'a/drivers/soc/thermal/{path} '.encode())]
        sp.run(['git', 'apply', '--no-index', '-p4', '-'], input=b'diff --git '+part, cwd=d, check=True)
    envelope = d/'ThermalEnvelope.h'
    # Keep the original per-sensor stepwise control when disabled, but
    # pressure still needs the poll time. Drain a stable residual target
    # below the hysteresis exit after switching out of damped mode.
    body = once(envelope.read_text(), '        if (!smoothDamped) return;',
                '        if (!smoothDamped) { tickNowMs = nowMs; return; }')
    envelope.write_text(once(body, 'in.target = smoothDamped\n',
                             'in.target = smoothDamped || (!throttle && in.target > 0 && trend == Trend::stable)\n'))
    toml = d/'board.toml'
    toml.write_bytes(elden.read('boards/elden/board.toml'))
    header = d/'ErhaiThermalConnectors.h'
    sp.run([sys.executable, '-B', d/'board-header.py', toml, header], check=True)
    header.write_text(once(header.read_text(), 'boards/erhai/', 'boards/elden/'))
    service = d/(MODULE+'.cpp')
    service.write_text(once(cooling(service.read_text()), 'using namespace sm8750thermal;',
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
    if b'thermal-raw-state\0' not in service or any(key.encode()+b'\0' not in service for key in CONTROLS):
        raise ValueError('missing thermal controls or pressure reporting')


def check_object(obj, original):
    from energy import abi
    verify(obj.read_bytes())
    exports, auth = abi(original)
    check_controls(obj, auth)
    if (exports, auth) != abi(obj):
        raise ValueError('thermal exports or authenticated targets changed')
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


def check_controls(obj, auth):
    # Kernel.framework sysctl_oid: parent +0, kind +20, arg1 +24, handler +48.
    def output(*args):
        return sp.check_output([*args, obj], text=True)
    def local(name):
        return f'__ZN12_GLOBAL__N_1{len(name)}{name}E'
    base, offset = re.search(r'sectname __data\s+segname __DATA\s+addr (0x\w+)\s+size \S+\s+offset (\d+)',
                             output('otool', '-l')).groups()
    symbols = {s:int(a,16)-int(base,16) for a,s in re.findall(r'^(\w+) d (\S+)$', output('llvm-nm','-n'), re.M)}
    rows = output('otool','-rv').split('Relocation information (__DATA,__data)')[1].split('Relocation information')[0]
    slots = {int(a,16):(kind,s) for a,kind,s in re.findall(r'^(\w+) .* (AUTH|UNSIGND)\s+False\s+(\S+)$', rows, re.M)}
    root = 'sysctl__kern_erhai_cpu_'
    parent, handler = local(root+'children'), local('config')+'P10sysctl_oidPviP10sysctl_req'
    data = obj.read_bytes()[int(offset):]
    ref = symbols[local(root+'cap0_khz')]
    for key, variable in CONTROLS.items():
        at = symbols.get(local(root+key))
        if (at is None or slots.get(at) != ('AUTH',parent) or slots.get(at+48) != ('AUTH',handler) or
                slots.get(at+24) != ('UNSIGND',local(variable)) or data[at+20:at+24] != data[ref+20:ref+24]):
            raise ValueError('wrong thermal sysctl binding: '+key)
        auth[parent] += 1
        auth[handler] += 1
