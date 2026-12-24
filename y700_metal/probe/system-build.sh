#!/bin/bash
# SPDX-License-Identifier: LicenseRef-MITNC-1.0
set -euo pipefail
cd "$(dirname "$0")"
mkdir -p out
bin=out/y700-system-probe
xcrun clang++ -target arm64e-apple-macos14.0 -std=c++20 -fobjc-arc -fblocks -O2 -Wall -Wextra -Werror \
  -I../native-metal/objc/NativeAdrenoMetalV2 -DOP1_SYSTEM=1 probe.mm -framework Foundation -framework Metal -framework IOSurface -framework IOKit -o "$bin"
codesign --force --sign - --timestamp=none --pagesize 4096 -i local.y700.system-probe "$bin"
codesign --verify --strict "$bin"
test "$(lipo -archs "$bin")" = arm64e
nm -u "$bin" | grep -F MTLCreateSystemDefaultDevice
"$bin" selftest
if "$bin" "$PWD/../native-metal/build/dist/NativeAdrenoMetal.bundle" /tmp/invalid device; then exit 1; fi
