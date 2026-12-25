#!/bin/bash
# SPDX-License-Identifier: LicenseRef-MITNC-1.0
set -euo pipefail
cd "$(dirname "$0")"
out=$(mktemp -d /private/tmp/y700-display-test.XXXXXX)
trap 'rm -rf "$out"' EXIT
if [[ $# -eq 1 && $1 == --dock-sleep ]]; then
    ../../bin/python3 -B test_host_sleep.py "$out"
elif [[ $# -ne 0 ]]; then
    echo "usage: bash test.sh [--dock-sleep]" >&2
    exit 2
fi
../../bin/python3 -B prepare.py "$out"
if [[ $# -eq 1 ]]; then bash test_worker.sh "$out"; fi
../../bin/python3 -B test_wide.py "$out"
../../bin/python3 -B output_test.py "$out"
dp="$out/drivers/soc/dp"
gop="$out/drivers/soc/display/NativeGopDisplay"
../../bin/python3 -B test_external.py "$gop/NativeGopDisplay.cpp"
xcrun clang++ -std=c++20 -Wall -Wextra -Werror -fsanitize=address,undefined -fno-sanitize-recover=all \
    -I../y700-macos/drivers/common/include -I../y700-macos/drivers/soc/usb/Sm8750Dwc3 -I"$dp" -I"$gop" -O1 test.cpp -o "$out/test"
"$out/test"
bash build.sh "$out/objects"
../../bin/llvm-nm -u "$out/objects/"*.o > "$out/imports"
for sym in y700_dp_snapshot y700_dp_acquire y700_dp_current y700_dp_release y700_dp_usb_config sm8750_port_events; do
    grep -qx "_${sym}$" "$out/imports"
done
if grep -E '___chkstk_darwin|erhai_usbss|___cxa_atexit|___dso_handle' "$out/imports"; then exit 1; fi
