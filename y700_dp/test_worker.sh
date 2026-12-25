#!/bin/bash
# SPDX-License-Identifier: LicenseRef-MITNC-1.0
set -euo pipefail
cd "$(dirname "$0")"
out=$1
dp=$out/drivers/soc/dp
drivers=../y700-macos/drivers
sed -n '/^    IOLock \*lock =/,/^public:/p' "$dp/Sm8750Dp.cpp" | sed 's/for (;;) {/for (int pass=0;pass<1;++pass) {/' > "$out/service.inc"
sed -n '/Poll and copy a coherent table/,/return updating?/p' "$dp/Sm8750Dp.cpp" > "$out/framebuffer.inc"
sed -n '/^    IOReturn setPowerState(/,/^    }$/p' "$dp/Sm8750Dp.cpp" | sed 's/) override {/) {/' > "$out/power.inc"
flags=(-Wall -Wextra -Werror -O1 -fsanitize=address,undefined -fno-sanitize-recover=all
       -I"$drivers/common/include" -I"$drivers/soc/power/Sm8750Power")
/usr/bin/clang -std=c11 "${flags[@]}" -c ../y700_dual/Y700Events.c -o "$out/events.o"
/usr/bin/clang++ -std=c++20 "${flags[@]}" -I"$dp" -I"$out" -I../y700_usb3/coexist \
  -I"$drivers/soc/usb/Sm8750Dwc3" -I"$out/drivers/soc/display/NativeGopDisplay" \
  -DY700_DOCK_SLEEP -DPORT_MODEL test_worker.cpp ../y700_peripherals/ports.cpp "$out/events.o" -o "$out/worker"
"$out/worker"
