#!/bin/bash
# SPDX-License-Identifier: LicenseRef-MITNC-1.0
set -euo pipefail
cd "$(dirname "$0")"
out=$(mktemp -d "/private/tmp/y700-ptn.XXXXXXXX")
trap 'rm -rf "$out"' EXIT
/usr/bin/clang++ -std=c++17 -O1 -Wall -Wextra -Werror -pthread -fsanitize=address,undefined \
    -fno-sanitize-recover=all test_ptn.cpp -o "$out/test"
"$out/test"
export PATH="$PWD/../../bin:$PATH"
mkdir "$out/Sm8750Dwc3"
cp ../../work/native-kexts/Sm8750Dwc3/Sm8750Dwc3.o "$out/Sm8750Dwc3/"
python3 -B - "$out" <<'PY'
import sys
from pathlib import Path
import board
out=Path(sys.argv[1])
board.dwc(out,out)
s=(out/'Y700Dwc.cpp').read_text()
release=s[s.index('bool handoffRelease()'):s.index('void handoffPark()')]
assert release.index('y700Quiesce(') < release.index('if (!halted)') < release.index('repeaterMode(true)') < release.index('handoffSet(kHoReleased)')
assert s.count('repeaterMode(false)')==1 and 'repeaterTuning(' not in s
assert 'coldSpmiWrite(kRepeaterPpid' not in s
PY
bash ../y700_headset/build.sh "$out"
llvm-nm -g "$out/Sm8750Dwc3/Sm8750Dwc3.o" > "$out/provider"
llvm-nm -g "$out/Y700Accessory.o" > "$out/client"
grep -Eq ' [SB] _y700_se5_active$' "$out/provider"
grep -Eq ' U _y700_se5_active$' "$out/client"
echo 'PASS arm64e DWC3 release order and shared SE5 provider/consumer'
