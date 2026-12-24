#!/bin/bash
# SPDX-License-Identifier: LicenseRef-MITNC-1.0
set -euo pipefail
cd "$(dirname "$0")"
mkdir -p out
xcrun clang++ -std=c++20 -Wall -Wextra -Werror -fobjc-arc -O2 -I../native-metal/objc/NativeAdrenoMetalV2 apple-reference.mm -framework Foundation -framework Metal -o out/reference
out/reference
