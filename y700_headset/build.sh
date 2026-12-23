#!/bin/bash
# SPDX-License-Identifier: LicenseRef-MITNC-1.0
set -eu
out="${1:?output directory required}"
mkdir -p "$out"
out="$(cd "$out" && pwd)"
cd "$(dirname "$0")"
exec /usr/bin/clang++ -target arm64e-apple-ios26.0 -Wno-incompatible-sysroot -O2 -mkernel \
  -ffreestanding -fno-rtti -fno-exceptions -ffixed-x18 -mno-red-zone -fno-jump-tables \
  -std=c++17 -Wall -Wextra -Werror -Wno-sign-conversion -Wno-shorten-64-to-32 \
  -I ../y700-macos/drivers/common/include -c Accessory.cpp -o "$out/Y700Accessory.o"
