#!/bin/bash
# SPDX-License-Identifier: LicenseRef-MITNC-1.0
set -euo pipefail
cd "$(dirname "$0")/native-metal"
pm4=cpp/pm4-a740
mkdir -p build/tests
xcrun clang++ -std=c++20 -Wall -Wextra -Wno-missing-field-initializers -Werror \
    -DNM_PM4_ENABLE_A8XX=1 -fsanitize=address,undefined -fno-omit-frame-pointer \
    -Ischema/include -I"$pm4/include" -I"$pm4/third_party/mesa-registers/generated" \
    "$pm4"/src/*.cpp "$pm4/tests/pm4_a740_test.cpp" -o build/tests/pm4
UBSAN_OPTIONS=halt_on_error=1 build/tests/pm4
