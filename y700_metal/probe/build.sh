#!/bin/bash
# SPDX-License-Identifier: LicenseRef-MITNC-1.0
set -euo pipefail
cd "$(dirname "$0")"
mkdir -p out
scratch=$(mktemp -d "$PWD/out/compile.XXXXXXXX")
trap 'rm -rf -- "$scratch"' EXIT
export TMPDIR="$scratch"
hdr=../native-metal/objc/NativeAdrenoMetalV2
bin=out/y700-metal-probe
xcrun clang++ -target arm64e-apple-macos14.0 -std=c++20 -fobjc-arc -fblocks -O2 -Wall -Wextra -Werror \
  -I"$hdr" probe.mm -framework Foundation -framework Metal -framework IOSurface -framework IOKit -o "$bin"
codesign --force --sign - --timestamp=none --pagesize 4096 -i local.y700.metal-probe "$bin"
codesign --verify --strict "$bin"
test "$(lipo -archs "$bin")" = arm64e
if nm -u "$bin" | grep -E 'MTLCreateSystemDefaultDevice|MTLCopyAllDevices'; then exit 1; fi
file "$bin"
