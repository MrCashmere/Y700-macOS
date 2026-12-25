# SPDX-License-Identifier: LicenseRef-MITNC-1.0
"""Stage only the checked offline policy and sensor readers. No upstream edits."""
from pathlib import Path
from hashlib import sha256
import os
import sys

root = Path(__file__).resolve().parents[2]
kit = Path(os.getenv('Y700_G3_G5', root/'integration/native-metal/g3-g5'))
dest = Path(sys.argv[1])
dest.mkdir(parents=True, exist_ok=True)

# The checked-in policy is sufficient for new builds. Keep the historical
# pinned source import available for side-by-side comparisons.
if "Y700_G3_G5" not in os.environ:
    import shutil
    for name in ("balanced.hpp", "performance.hpp", "Sensors.hpp", "check.cpp", "tests.cpp"):
        shutil.copyfile(Path(__file__).parent / "policy" / name, dest / name)
    sys.exit(0)

def load(name, expected):
    data = (kit/name).read_bytes()
    if sha256(data).hexdigest() != expected:
        raise ValueError(f'Unexpected input for Y700 performance service: {name}')
    return data.decode('utf8')

v2 = load('power-v2/service/policy.hpp', '471d301d8b74c389b9ee2fbc1c208d41bc06afb3aea5de6e249c9654569fb8e2')
(dest/'balanced.hpp').write_text(v2)
(dest/'performance.hpp').write_text(load('soc-performance/src/performance.hpp',
    'dd2e6c4910f6b586e745a45eefaf85dda8f3e1dc5fb5c3da12b48caf6f0efe0a'))
verified = load('soc-performance/src/soc.cpp',
    'c0953f1130f0c30b86a68b490290bda9d3410083b8a0705e4e0a559d374d5238')
# Leave out both original entry points, trial lock and the trial time limit.
src = verified[:verified.index('static bool lockedBinary(')]
# Keep the controller alive when dark. Unknown display, cooling or energy-saving
# state must disallow P1, while the ordinary V2 thermal governor still applies.
thermal = verified[verified.index('static bool readThermals('):verified.index('int main(')]
thermal = thermal.replace('    if(a<0 || b<0 || g<0)return false;\n', '')
thermal = thermal.replace('if(lit<0)return false;', 's.screen=lit>=0;')
src = src.replace('number(e.p,CFSTR("ExternalOnline"))==0',
    '''number(e.p,CFSTR("Y700InputPort"))==0 &&
            number(e.p,CFSTR("LongPortOnline"))==0 && number(e.p,CFSTR("ShortPortOnline"))==0 &&
            number(e.p,CFSTR("ConnectorStatusKnown"))==1 && number(e.p,CFSTR("ExternalOnline"))==0''')
if 'ShortPortOnline' not in src or 's.screen=lit>=0;' not in thermal:
    raise ValueError("unrecognized sensor reader")
(dest/'Sensors.hpp').write_text(src+thermal)
(dest/'check.cpp').write_text(load('soc-performance/lab/check.cpp',
    '02bd7a8c605b90831dc56e3d92840d2a9dc08de297e228c5f642abb682ff6df0'))
(dest/'tests.cpp').write_text(load('power-v2/service/tests.cpp',
    '2116998a423dacf5bb774b0c95f8b062fa8ffb2176c2cfd13bc9aa40d9f59d08'))
(dest/'tune.cpp').write_text(load('power-v2/service/tune.cpp',
    '12261773ebeaa69658be928f4dfe09de4e683fbfc148cdacb67234ccd1bb9644'))
(dest/'policy.hpp').write_text(v2)
