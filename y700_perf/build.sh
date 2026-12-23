#!/bin/bash
# SPDX-License-Identifier: LicenseRef-MITNC-1.0
set -euo pipefail
if [[ -n "${Y700_BUILD_OUT:-}" && "$Y700_BUILD_OUT" != /* ]]; then
    Y700_BUILD_OUT="$PWD/$Y700_BUILD_OUT"
fi
cd "$(dirname "$0")"
base=$(cd ../.. && pwd)
out="${Y700_BUILD_OUT:-$base/peripheral-build/f1.1}/perf"
work="$out/work"
mkdir -p "$work"
export TMPDIR="$work"
python3 -B prepare.py "$work"
flags=(-arch arm64 -std=c++17 -O2 -g0 -Wall -Wextra -Werror -mmacosx-version-min=14.0 -I"$work" -framework CoreFoundation -framework IOKit)
testflags=(-fsanitize=address,undefined -fno-sanitize-recover=all)
xcrun clang++ "${flags[@]}" -framework SystemConfiguration daemon.cpp -o "$work/y700-perf"
xcrun clang++ "${flags[@]}" "${testflags[@]}" -I"$base/latest/y700-macos/drivers/soc/gpu/Sm8750Gpu" "$work/tests.cpp" -o "$work/test-v2"
xcrun clang++ "${flags[@]}" "${testflags[@]}" "$work/check.cpp" -o "$work/test-p1"
xcrun clang++ "${flags[@]}" "${testflags[@]}" test.cpp -o "$work/test-perf"
"$work/test-v2"
"$work/test-p1"
"$work/test-perf"
plutil -lint local.y700.perf.plist
codesign --force --sign - --timestamp=none --identifier local.y700.perf "$work/y700-perf"
codesign --verify --strict "$work/y700-perf"
install -m 755 "$work/y700-perf" "$out/y700-perf"
install -m 644 local.y700.perf.plist "$out/local.y700.perf.plist"
file "$out/y700-perf"
shasum -a 256 "$out/y700-perf" "$out/local.y700.perf.plist"
