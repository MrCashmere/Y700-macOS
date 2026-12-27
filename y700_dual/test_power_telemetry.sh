#!/bin/bash
# SPDX-License-Identifier: LicenseRef-MITNC-1.0
set -euo pipefail
cd "$(dirname "$0")"
export PATH="$PWD/../../bin:$PATH"
w=$(mktemp -d /private/tmp/y700-supply.XXXXXXXX)
trap 'rm -rf "$w"' EXIT
[[ $# == 0 || ( $# == 1 && "$1" == --estimates ) ]] || exit 2
python3 -B -c 'import power_telemetry as t,sys; w=t.Path(sys.argv[1]); t.prepare(w); t.host_fixture(w)' "$w"
if [[ $# == 1 ]]; then
    python3 -B -c 'import power_telemetry as t,sys; t.direct(t.Path(sys.argv[1]))' "$w"
fi
python3 -B -c 'import power_telemetry as t,sys; t.bounded(t.Path(sys.argv[1]))' "$w"
p=../y700-macos/drivers/soc/power
inc=(-I"$w" -I"$p/protocol" -I"$p" -I"$p/Sm8750Power")
flags=(-O1 -fsanitize=address,undefined -fno-sanitize-recover=all -Wall -Wextra -Werror)
cc -std=c11 "${inc[@]}" "${flags[@]}" -c "$w/BatteryBattmgr.c" -o "$w/codec.o"
c++ -std=c++17 "${inc[@]}" "${flags[@]}" -I"$w/host" test_power_telemetry.cpp "$w/codec.o" -o "$w/test"
"$w/test"
/usr/bin/clang -target arm64e-apple-macosx26.0 -mkernel -ffreestanding -ffixed-x18 -mno-red-zone \
    -mgeneral-regs-only -fno-builtin -fno-jump-tables -O2 "${inc[@]}" -c "$w/BatteryBattmgr.c" -o "$w/kernel.o"
file "$w/kernel.o"

if [[ $# == 1 ]]; then
    c++ -std=c++17 "${inc[@]}" "${flags[@]}" tests/elden_charge_limit.cpp "$w/codec.o" -o "$w/limits"
    "$w/limits"
fi
