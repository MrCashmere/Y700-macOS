#!/bin/bash
# SPDX-License-Identifier: LicenseRef-MITNC-1.0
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
import hashlib,re,subprocess,sys
from pathlib import Path
out,data=map(lambda name: Path(name).resolve(), sys.argv[1:])
blob=bytes(map(int,(data/'wave.inc').read_text().split(',')))
if hashlib.sha256(blob).hexdigest()!='84598d2a5130f7fe6bccba5cfbcafa1341d2d5bfe2f7d1361142cb78783ce79d':
    raise ValueError("unexpected vendor waveform")
# Match the Apple arm64e kernel ABI and callback signing used by additions.py.
obj=out/'pulse.o'
subprocess.run(['/usr/bin/clang++','-target','arm64e-apple-macosx26.0','-mkernel',
    '-std=c++17','-O2','-ffreestanding','-ffixed-x18','-mno-red-zone','-fno-jump-tables',
    '-fno-rtti','-fno-exceptions','-fno-c++-static-destructors','-Wall','-Wextra','-Werror',
    '-Wno-sign-conversion','-Wno-shorten-64-to-32','-mgeneral-regs-only','-fno-builtin',
    '-I','../y700_av','-I','../y700-macos/drivers/common/include','-I',data,
    '-c','pulse.cpp','-o',obj],check=True)
syms=subprocess.check_output(['llvm-nm','-g',obj],text=True)
if '_y700_pulse' not in syms or '_y700_covered' not in syms:
    raise ValueError("missing board entry or lid check")
asm=subprocess.check_output(['llvm-objdump','-d',obj],text=True)
if re.search(r'\s(?:blr|br)\s+x[0-9]+',asm) or 'blraa' not in asm or b'__mod_init_func' in obj.read_bytes():
    raise ValueError('unexpected haptic I2C callbacks or initializer')
print("PASS Y700 AW86937 target object and waveform digest")
PY
/usr/bin/clang++ -std=c++17 -O1 -fsanitize=address,undefined -fno-sanitize-recover=all -Wall -Wextra -Werror -I "$data" host.cpp -o "$out/test"
"$out/test"
