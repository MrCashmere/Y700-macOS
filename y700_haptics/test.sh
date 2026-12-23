#!/bin/bash
# SPDX-License-Identifier: BSD-2-Clause-Patent
set -euo pipefail
cd "$(dirname "$0")"
export PATH="$(pwd)/../../bin:$PATH"
export PYTHONDONTWRITEBYTECODE=1
out=$(mktemp -d "${TMPDIR:-/private/tmp}/y700-haptic.XXXXXXXX")
trap 'rm -rf -- "$out"' EXIT
data=${1:-../../peripheral-build/private}
if [[ ! -f "$data/wave.inc" ]]; then
    echo "Missing private wave.inc. Run y700_peripherals/inputs.py first." >&2
    exit 2
fi
python3 -B - "$out" "$data" <<'PY'
import hashlib,runpy,subprocess,sys
from pathlib import Path
out,data=map(lambda name: Path(name).resolve(), sys.argv[1:])
blob=bytes(map(int,(data/'wave.inc').read_text().split(',')))
if hashlib.sha256(blob).hexdigest()!='84598d2a5130f7fe6bccba5cfbcafa1341d2d5bfe2f7d1361142cb78783ce79d':
    raise ValueError("unexpected vendor waveform")
cc=runpy.run_path('../y700_av/build.py')['cc']
obj=out/'pulse.o'
cc(Path('pulse.cpp'),obj,['-I',data])
if '_y700_pulse' not in subprocess.check_output(['llvm-nm','-g',obj],text=True):
    raise ValueError("missing board entry")
print("PASS Y700 AW86937 target object and waveform digest")
PY
/usr/bin/clang++ -std=c++17 -O2 -Wall -Wextra -Werror -I "$data" host.cpp -o "$out/test"
"$out/test"
