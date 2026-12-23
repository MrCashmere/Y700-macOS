#!/bin/bash
# SPDX-License-Identifier: LicenseRef-MITNC-1.0
set -euo pipefail
cd "$(dirname "$0")"
out=$(mktemp -d /private/tmp/y700-loan.XXXXXXXX)
trap 'rm -rf "$out"' EXIT
export PATH="$PWD/../../bin:$PATH"
# Exercise the shipping manager decisions, not a second copy of their if/else
# logic. Stop the real staging function at its compiler boundary.
python3 -B - "$out" <<'PY'
import sys,host_build
from pathlib import Path
out=Path(sys.argv[1])
class Staged(Exception): pass
def staged(source, obj, includes):
    assert source==out/'Y700Host.cpp'
    raise Staged()
host_build.kernel=staged
try:
    host_build.build(out,out)
except Staged:
    pass
else:
    raise RuntimeError("host generation did not reach kernel compile")
for version,path in [('r2',host_build.host/'Sm8750UsbHost.cpp'),('r3',out/'Y700Host.cpp')]:
    s=path.read_text()
    start=s.index('    const bool detached = session.follow(')
    end=s.index('    if (gLive.active && nowMs() >= gLive.nextPoll)',start)
    body=s[start:end]
    for call in ['y700LoanAvailable(', 'y700Returned(']:
        assert body.count(call)==int(version=='r3')
    (out/(version+'.inc')).write_text(body)
PY
d=../y700-macos/drivers
usb="$d/soc/usb"
clang++ -std=c++17 -O1 -Wall -Wextra -Werror -fsanitize=address,undefined \
  -fno-sanitize-recover=all -I"$out" -I"$usb/host/Sm8750UsbHost" \
  -I"$usb/Sm8750Dwc3" -I"$d/common/include" -I"$d/common/smmu" \
  -I"$d/soc/power/Sm8750Power" test_loan.cpp -o "$out/test"
"$out/test"
