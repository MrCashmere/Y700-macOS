#!/bin/bash
set -euo pipefail
cd "$(dirname "$0")"
src=../y700-macos
tools=${Y700_TOOLS:-../../bin}
if [[ ! -f stock_phy.inc ]]; then /usr/bin/python3 stock_phy.py; fi
echo '01f21ebd0ee602d02e178b476b184efdc330785f37de60cb45f2c88c2ce3b9e2  stock_phy.inc' | shasum -a 256 --check
usb=$src/drivers/soc/usb
out=$(mktemp -d)
trap 'rm -f "$out/ErhaiUsbHostBoard.h" "$out/test.o" "$out/test.asm"; rmdir "$out"' EXIT
"$tools"/python3 -B "$usb/host/board-header.py" "$src/boards/erhai/board.toml" "$out/ErhaiUsbHostBoard.h"
"$tools"/clang++ -target arm64e-apple-ios26.0 -std=c++17 -Wall -Wextra -Werror -O2 -ffreestanding -fno-exceptions -fno-rtti -mbranch-protection=pac-ret+b-key -mno-red-zone -ffixed-x18 -fno-jump-tables -mgeneral-regs-only -fno-builtin -I"$out" -I"$src/drivers/soc/dp" -I"$src/drivers/common/include" -I"$src/drivers/common/smmu" -I"$usb/host/Sm8750UsbHost" -I"$usb/Sm8750Dwc3" -I"$src/drivers/soc/power/Sm8750Power" -c check_arm.cpp -o "$out/test.o"
"$tools"/llvm-objdump -d "$out/test.o" > "$out/test.asm"
if grep -E '[[:space:]](blr|br)[[:space:]]' "$out/test.asm"; then exit 1; fi
file "$out/test.o"
symbols=$("$tools"/llvm-nm -C --defined-only "$out/test.o")
for action in start poll withdraw finish; do
    if ! grep -Fq "y700::Standalone<y700::Backend>::$action(" <<<"$symbols"; then
        echo "missing arm64e entry $action" >&2
        exit 1
    fi
done
imports=$("$tools"/llvm-nm -u "$out/test.o")
echo "$imports"
if grep -Evq '^(__ZN4y7007Backend(11glueClockedEv|2rdEy|2wrEyj|7delayUsEj|7sleepMsEj)|___stack_chk_(fail|guard)|_mem(cpy|set))$' <<<"$imports"; then
    echo 'unexpected external dependency in standalone USB 3 driver' >&2
    exit 1
fi
