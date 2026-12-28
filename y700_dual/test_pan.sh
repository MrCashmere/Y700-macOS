#!/bin/bash
# SPDX-License-Identifier: LicenseRef-MITNC-1.0
set -euo pipefail
cd "$(dirname "$0")"
work=$(mktemp -d "${TMPDIR:-/tmp}/y700-pan.XXXXXX")
trap 'rm -rf "$work"' EXIT
drivers=../y700-macos/drivers
power=$drivers/soc/power
inc=(-I"$drivers/common/include" -I"$power/Sm8750Power")
flags=(-O1 -fsanitize=address,undefined -fno-sanitize-recover=all -DSM8750_PORT_EVENTS_TEST "${inc[@]}")
"${CC:-clang}" -std=c11 -Wall -Wextra -Werror "${flags[@]}" -c Y700Events.c -o "$work/events.o"
for test in "$power"/Sm8750Power/tests/port_events_host.cpp test_pan.cpp; do
    "${CXX:-clang++}" -std=c++17 -Wall -Wextra -Werror "${flags[@]}" "$test" "$work/events.o" -o "$work/test"
    "$work/test"
done
cp Y700Pan.h "$work/UsbcPan.h"
"${CXX:-clang++}" -std=c++17 "${flags[@]}" -I"$work" -I"$power" -I"$power/protocol" "$power/tests/charge.cpp" -o "$work/charge"
"$work/charge"
"${CC:-clang}" -target arm64e-apple-macosx26.0 -mkernel -ffreestanding -ffixed-x18 -mno-red-zone \
    -mgeneral-regs-only -fno-builtin -fno-jump-tables -O2 "${inc[@]}" -c Y700Events.c -o "$work/kernel.o"
file "$work/kernel.o"
