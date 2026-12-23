#!/bin/bash
# SPDX-License-Identifier: LicenseRef-MITNC-1.0
set -euo pipefail
cd "$(dirname "$0")"
export PATH="$PWD/../../bin:$PATH" PYTHONDONTWRITEBYTECODE=1
work=$(mktemp -d /private/tmp/y700-idle.XXXXXXXX)
trap 'rm -rf "$work"' EXIT
python3 -B test.py "$work"
opts=(-std=gnu11 -Wall -Wextra -Werror -I"$work")
xcrun clang "${opts[@]}" -O1 -g -fsanitize=address,undefined -fno-sanitize-recover=all \
    test.c -o "$work/test"
"$work/test"
env -u SDKROOT "$(xcrun --find clang)" -mkernel -Werror=sign-conversion "${opts[@]}" -O2 -DREPORT_ONLY -target arm64e-apple-ios26.0 -ffreestanding \
    -nostdinc -isystem "$(xcrun clang -print-resource-dir)/include" -fno-builtin \
    -mno-red-zone -ffixed-x18 -mgeneral-regs-only -fstack-usage \
    -c test.c -o "$work/report.o"
file "$work/report.o" | grep 'arm64e'
nm "$work/report.o" | grep ' T _sm8750_cpuidle_format$'
cat "$work/report.su"
echo 'PASS isolated report routines only (not a linked XNU kernel)'
