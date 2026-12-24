#!/bin/bash
# SPDX-License-Identifier: BSD-2-Clause-Patent
set -euo pipefail
cd "$(dirname "$0")"
tools=${Y700_TOOLS:-../../../bin}
work=../../../work
soc=../../y700-macos/drivers/soc
audio="$soc/audio/Sm8750Audio"
out=$(mktemp -d)
trap 'rm -rf "$out"' EXIT
"$tools/python3" -B stock_dp.py --out "$out/DpGraph.inc"
inc=(-I"$out" -I"$work" -I"$audio" -I"$soc/audio" -I"$soc/dp")
warnings=(-Wall -Wextra -Werror)
target=(-target arm64e-apple-macosx26.0 -O2 -mkernel -fapple-kext -ffreestanding -fno-builtin
        -fno-exceptions -fno-rtti -mno-red-zone -ffixed-x18 -fno-jump-tables -mgeneral-regs-only)
for f in Graph arm; do
    /usr/bin/clang++ -std=c++20 "${target[@]}" "${inc[@]}" "${warnings[@]}" -c "$f.cpp" -o "$out/$f.o"
done
"$tools/llvm-nm" -C --defined-only "$out/arm.o" > "$out/symbols"
for name in start stop receive next recovered; do
    grep -Fq "y700dpa::Output<y700dpa::Backend>::$name(" "$out/symbols"
done
"$tools/llvm-nm" -u "$out/arm.o" "$out/Graph.o" > "$out/imports"
if grep -Ei 'y700_dp_|y700_dual|accessory_|headphones|speaker_|prm_clock|y700_usb3|_hostSwitch' "$out/imports"; then exit 1; fi
objects="$work/native-kexts/ErhaiAudio"
"$tools/llvm-nm" -g --defined-only "$objects"/{AudioSequence,Sm8750AudioReach,Sm8750Gpr}.o |
    awk '{print $NF}' > "$out/exports"
grep -E '^_(ar|gpr)_' "$out/imports" | sort -u > "$out/audio"
while read -r symbol; do
    grep -Fqx "$symbol" "$out/exports" || { echo "missing ErhaiAudio symbol $symbol" >&2; exit 1; }
done < "$out/audio"
echo "Audio imports matched to existing ErhaiAudio objects: $(wc -l < "$out/audio" | tr -d ' ')"
"$tools/llvm-objdump" -d "$out/arm.o" "$out/Graph.o" > "$out/asm"
grep -Eq '[[:space:]](blraa|braa)[[:space:]]' "$out/asm"
if grep -E '[[:space:]](br|blr)[[:space:]]+x[0-9]+' "$out/asm"; then exit 1; fi
file "$out/arm.o" "$out/Graph.o"
flags=(-O1 -g -fsanitize=address,undefined -fno-sanitize-recover=all)
for src in "$work/Sm8750AudioReach.c" "$work/AudioSequence.c" "$audio/Sm8750Gpr.c"; do
    clang -std=c11 "${warnings[@]}" "${flags[@]}" "${inc[@]}" -c "$src" -o "$out/$(basename "$src").o"
done
clang++ -std=c++20 "${warnings[@]}" "${flags[@]}" "${inc[@]}" Graph.cpp test.cpp "$out"/*.c.o -o "$out/check"
"$out/check"
clang++ -std=c++20 "${warnings[@]}" "${flags[@]}" "${inc[@]}" Graph.cpp test_route.cpp "$out"/*.c.o -o "$out/route"
"$out/route"
