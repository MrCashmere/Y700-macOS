#!/bin/bash
# SPDX-License-Identifier: LicenseRef-MITNC-1.0
set -euo pipefail
cd "$(dirname "$0")"
export PATH="$PWD/../../bin:$PATH"
tmp="$(mktemp -d)"
trap 'rm -rf "$tmp"' EXIT
bash build.sh "$tmp"
llvm-nm -g "$tmp/Y700Accessory.o" > "$tmp/exports"
grep -Eq ' [SB] _y700_audio_mask$' "$tmp/exports"
grep -Eq ' [SB] _y700_audio_epoch$' "$tmp/exports"
llvm-objdump -d "$tmp/Y700Accessory.o" > "$tmp/switch.s"
grep -q 'blraa' "$tmp/switch.s"
if grep -Eq '[[:space:]](blr|br)[[:space:]]+x[0-9]+' "$tmp/switch.s"; then
    echo "Unauthenticated callback in Y700Accessory" >&2
    exit 1
fi
python3 -B -c 'from overlay import *; build(Path(sys.argv[1]))' "$tmp"
audio=../y700-macos/drivers/soc/audio/Sm8750Audio
for t in test_graph.c ../y700_av/verify_mi2s.c; do
    clang -std=c11 -O2 -Wall -Wextra -Werror -I "$tmp" -I "$audio" "$t" "$tmp/AudioSequence.c" \
        "$tmp/Sm8750AudioReach.c" "$audio/Sm8750Gpr.c" -o "$tmp/test"
    "$tmp/test"
done
clang++ -std=c++17 -Wall -Wextra -Werror -I "$tmp" test.cpp -o "$tmp/board"
"$tmp/board"
clang++ -std=c++17 -O1 -Wall -Wextra -Werror -fsanitize=address,undefined \
    -fno-sanitize-recover=all test_grant.cpp -o "$tmp/grant"
"$tmp/grant"
clang++ -std=c++17 -Wall -Wextra -Werror test_worker.cpp -o "$tmp/worker"
"$tmp/worker"
llvm-objdump -d "$tmp/AudioSequence.o" > "$tmp/seq.s"
grep -q '#0x307a' "$tmp/seq.s"
grep -q 'blraa' "$tmp/seq.s"
grep -q 'braa' "$tmp/seq.s"
echo PASS arm64e kernel objects and AudioSequence authenticated calls
sed '/^#include "Wcd9390.h"/d' "$tmp/Wcd9390.cpp" > "$tmp/WcdTest.inc"
clang++ -std=c++17 -Wall -Wextra -Werror -I "$tmp" test_swr.cpp -o "$tmp/swr"
"$tmp/swr"
if [[ -f ../y700_peripherals/ports.cpp ]]; then
    clang++ -std=c++17 -Wall -Wextra -Werror -I "$tmp" test_ports.cpp -o "$tmp/ports"
    "$tmp/ports"
fi
if [[ ${1:-} == --link ]]; then python3 -B link_test.py; fi
