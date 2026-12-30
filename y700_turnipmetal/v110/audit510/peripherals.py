# SPDX-License-Identifier: LicenseRef-MITNC-1.1
"""Run ordinary read-only power/thermal telemetry and sensor policies from FC sources.

Inputs are deterministic synthetic values only. The executable uses the actual
PowerSourceMap, AutoStream, AutoRotate, SensorsPolicy, SensorsFixed, SensorsOrient,
Thermistor and ThermalNotifyMap implementations. No IOKit actions, sensors, display,
USB/charge control, MMIO or on-device data. The C++ caller supplies events and
observes desired decisions, not an actual WindowServer or transport.
"""
from pathlib import Path
import os
import subprocess as sp
import sys

BASE = 'y700-macos/'
POW = BASE + 'drivers/soc/power/PowerSourceMap.h'
VAL = BASE + 'drivers/soc/power/PowerValues.h'
CON = BASE + 'drivers/soc/power/Sm8750Power/ChargeContract.h'
BAT = BASE + 'drivers/soc/power/protocol/BatteryBattmgr.h'
STREAM = BASE + 'drivers/soc/sensors/Sm8750Rotate/AutoStream.c'
ROTATE = BASE + 'drivers/soc/sensors/Sm8750Rotate/AutoRotate.c'
POLICY = BASE + 'drivers/soc/sensors/Sm8750Sensors/SensorsPolicy.c'
NTC = BASE + 'drivers/soc/thermal/Thermistor.h'
PRESSURE = BASE + 'userland/thermald/ThermalNotifyMap.h'

# Independent expected observations from documented wire units and explicit event
# timeline. Each row has its own feature contract; no random/repeated launches.
CASES = {
471: ('Gauge units and half-percent rounding on an ordinary FC pack', [POW,BAT], [1,83,12000,12140,9900,4000]),
472: ('Pack metadata validity at inclusive voltage and capacity bounds', [POW], [1,1,0]),
473: ('Raw remaining capacity accepts specified gauge headroom only', [POW], [1,0,0]),
474: ('Gauge sign convention and signed battery mW on charge and discharge', [POW], [1500,6000,1,-1250,-5000,0]),
475: ('Model-reported online state overrides raw online in both directions', [POW,VAL], [0,0,0,1,1,1]),
476: ('Supervised full decision supersedes stale raw full status', [POW,VAL], [1,0,0,1,1,0]),
477: ('Published charge-limit reason is separate from a non-limit holding path', [POW,VAL], [0,16777216,0,1,0]),
478: ('Advertised contract rating expires inclusively and ignores future timestamps', [POW,CON], [1,9000,2500,0,5000,2000,0]),
479: ('Status refresh pending suppresses stale contract and HVC menu publication', [POW,CON,VAL], [1,2,1,0,5000,2000,1,0]),
480: ('Adapter property precedes raw USB-type fallback in displayed source kind', [POW], [3,7]),
481: ('Displayed QC kind recognizes reported HVDCP over a conflicting adapter kind', [POW], [4,1]),
482: ('Active source class and adapter hint take precedence for displayed path labels', [POW,VAL], [8,7,6,4,8]),
483: ('PD status without a decoded contract classifies only an observed sink', [POW,CON], [0,6,2]),
484: ('Adapter rating and measured pump input power are independent telemetry values', [POW,VAL], [80,10000,2300,10000,2300,23000,23]),
485: ('Raised advertised rating is not substituted for live system measurements', [POW,VAL], [18,9000,2000,5000,1500,7500]),
486: ('Fallback adapter current and low measured source voltage remain distinct', [POW], [1500,500,5000,3000]),
487: ('Missing, zero and reverse input-current samples do not invent measured input mW', [POW,BAT], [0,0,0,0,2000]),
488: ('Half-mW signed rounding, measured system load and nonnegative load clamp', [POW], [6002,7502,1500,0,-6002,6502]),
489: ('Time-to-full and time-to-empty appear only in applicable charge direction', [POW,VAL], [65535,60,120,65535,65535,65535]),
490: ('Negative, real zero and missing cycle-count observations remain distinct', [POW,BAT], [0,0,1,0,0]),
491: ('Custom first-event deadline and single rearm limit across successive sessions', [STREAM], [0,2,1,1,1,2,0]),
492: ('Consumer close cancels an unsent watchdog rearm and reopen renews budget', [STREAM], [0,2,0,2,1]),
493: ('First event delivered exactly at watchdog deadline avoids an unnecessary rearm', [STREAM], [2,0,0,0]),
494: ('Consumer withholding send acknowledgment creates no phantom request timeout', [STREAM], [1,0,0,0,1,8000]),
495: ('Disable timeout while consumer off still needs cleanup and then remains off', [STREAM], [1,0,2,0,0,0,1]),
496: ('Refused disable while off stays off; new consumer open clears backoff', [STREAM], [0,1210,0,0,1]),
497: ('Error event during an outstanding disable preserves its response completion', [STREAM], [1,0,0,1,0,0,0]),
498: ('Nonpower-of-two retry ceiling saturates instead of overshooting', [STREAM], [300,600,1000,1000,4]),
499: ('Interleaved independent stream timeout does not interrupt healthy consumer', [STREAM], [1,1,2,0,1,1]),
500: ('Custom request timeout and retry boundary cross 32-bit uptime without wrap', [STREAM], [1,1,1,4294968000,0,2]),
501: ('Unrelated and noncardinal readings during rotation confirmation do not update shown angle', [ROTATE,POLICY], [90,90,0,0,90,1,90]),
502: ('Another edge while a rotation is pending waits and settles after confirmation', [ROTATE,POLICY], [-1,-1,-1,270]),
503: ('Touch-backend backoff delivers latest shown rotation, not stale failed angle', [ROTATE,POLICY], [90,-1,7000,180,0]),
504: ('Flat reading and return to manual choice edge do not clear manual hold', [ROTATE,POLICY], [1,1,-1,-1]),
505: ('Configured attached-cover force takes priority over user sensor lock', [ROTATE,POLICY], [1,180,0,180]),
506: ('Observation-only requests leave real confirmed rotation and interval unchanged when edge changes', [ROTATE,POLICY], [90,-1,0,0,270]),
507: ('Repeated readback of confirmed angle is idempotent and not mistaken for manual rotation', [ROTATE,POLICY], [1,0,-1,-1,0]),
508: ('Read-only NTC resistance conversion uses exact rational units across different ADC scales and large intermediate', [NTC], [33333,2168021,6553400000]),
509: ('NTC table interpolation at independent arbitrary resistances and out-of-table saturation', [NTC], [25600,25088,26112,-40960,130048]),
510: ('Thermal pressure telemetry maps defined states and suppresses unknown and duplicate publications', [PRESSURE], [0,1,3,4,0,0,1,1]),
}

def run(ctx):
    root = Path(ctx.root).resolve()
    out = Path(ctx.out).resolve() / 'peripherals-probe'
    out.mkdir()
    src = root / BASE
    here = Path(__file__).resolve().parent
    log = out / 'compiler.log'
    def invoke(args):
        args=list(map(str,args))
        r=sp.run(args,cwd=root,stdout=sp.PIPE,stderr=sp.STDOUT,timeout=120,
                 env=dict(os.environ, UBSAN_OPTIONS='halt_on_error=1', PYTHONDONTWRITEBYTECODE='1'))
        with log.open('ab') as f:
            f.write(('$ '+' '.join(args)+'\n').encode());f.write(r.stdout)
        if r.returncode: raise RuntimeError(f'peripheral compiler or probe exited {r.returncode}; {log}')
        return r.stdout.decode()
    sensors = src/'drivers/soc/sensors'
    fixed = sensors/'Sm8750Sensors'
    rotate = sensors/'Sm8750Rotate'
    power = src/'drivers/soc/power'
    thermal = src/'drivers/soc/thermal'
    invoke([sys.executable,'-B',sensors/'board-header.py',src/'boards/erhai/board.toml',out/'ErhaiSensorsBoard.h'])
    flags=['-O1','-g','-Wall','-Wextra','-Werror','-fsanitize=undefined','-fno-sanitize-recover=all']
    includes=['-I',out,'-I',fixed,'-I',rotate,'-I',src/'drivers/common/include',
              '-I',power,'-I',power/'protocol','-I',power/'Sm8750Power','-I',thermal,'-I',src/'userland/thermald']
    objects=[]
    for source in [rotate/'AutoStream.c',rotate/'AutoRotate.c',fixed/'SensorsPolicy.c', fixed/'SensorsFixed.c',fixed/'SensorsOrient.c']:
        obj=out/(source.stem+'.o')
        invoke([os.environ.get('CC','cc'),'-std=c11',*flags,*includes,'-c',source,'-o',obj])
        objects.append(obj)
    exe=out/'probe'
    invoke([os.environ.get('CXX','c++'),'-std=c++17',*flags,*includes,here/'peripherals_probe.cpp',*objects,'-o',exe])
    raw=invoke([exe]);(out/'probe.stdout').write_text(raw)
    actual={}
    for line in raw.splitlines():
        i,*values=map(int,line.split())
        if i in actual: raise ValueError(f'duplicate R{i}')
        actual[i]=values
    if list(actual)!=list(CASES):raise ValueError('peripherals probe inventory differs')
    for i,(title,source,wanted) in CASES.items():
        ctx.row(i,title,source,actual[i],wanted)
