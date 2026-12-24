#!/bin/bash
# SPDX-License-Identifier: GPL-2.0-only
set -euo pipefail
here=$(cd "$(dirname "$0")" && pwd)
root="$here/../../.."
src="$root/y700-macos/drivers"
out=$(mktemp -d)
trap 'rm -rf "$out"' EXIT
"$root/../bin/python3" -B "$here/../bridge.py" "$out"
dp="$out/drivers/soc/dp"
grep -Fq 'wr(fDp, kHwDpP0 + kHwP0CompressionDto, 0u);' "$dp/Sm8750DpBridge.cpp" ||
    { echo "DP compression path changed. Recheck the study assumptions."; exit 1; }
/usr/bin/clang++ -std=c++20 -Wall -Wextra -Werror -O1 -fsanitize=address,undefined \
    -fno-sanitize-recover=all -I"$src/common/include" -I"$src/soc/usb/Sm8750Dwc3" \
    -I"$dp" -I"$out/drivers/soc/display/NativeGopDisplay" "$here/check.cpp" -o "$out/check"
"$out/check" "$@"
