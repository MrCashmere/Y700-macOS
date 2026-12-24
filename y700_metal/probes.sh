#!/bin/bash
# SPDX-License-Identifier: LicenseRef-MITNC-1.0
set -eu
here=$(cd "$(dirname "$0")" && pwd)
mkdir -p build/probes
for arch in arm64 arm64e; do
    file="build/probes/g5-$arch"
    xcrun clang++ -target "$arch-apple-macos14.0" -Wall -Wextra -Werror -fobjc-arc -std=c++20 -O2 -Icpp/air-to-nir/include -Iobjc/NativeAdrenoMetalV2 "$here/g5-probe.mm" -framework Foundation -framework Metal -framework IOKit -o "$file"
    codesign --force -s - --pagesize 4096 "$file"
    codesign -v --strict "$file"
done
