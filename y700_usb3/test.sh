#!/bin/bash
set -euo pipefail
cd "$(dirname "$0")"
src=../y700-macos
tools=${Y700_TOOLS:-../../bin}
if [[ ! -f stock_phy.inc ]]; then /usr/bin/python3 stock_phy.py; fi
echo '01f21ebd0ee602d02e178b476b184efdc330785f37de60cb45f2c88c2ce3b9e2  stock_phy.inc' | shasum -a 256 --check
usb=$src/drivers/soc/usb
out=$(mktemp -d)
trap 'rm -f "$out/ErhaiUsbHostBoard.h" "$out/test"; rmdir "$out"' EXIT
"$tools"/python3 -B "$usb/host/board-header.py" "$src/boards/erhai/board.toml" "$out/ErhaiUsbHostBoard.h"
for t in test_mixed.cpp test_gen2.cpp test_warm.cpp test_route.cpp test_session.cpp test_phy.cpp test_host.cpp "$usb/host/Sm8750UsbHost/tests/xhcihost_host.cpp" "$usb/host/tests/host_session.cpp"; do
    c++ -std=c++17 -Wall -Wextra -Werror -fsanitize=address,undefined -fno-sanitize-recover=all -I"$out" -I"$src/drivers/soc/dp" -I"$src/drivers/common/include" -I"$src/drivers/common/smmu" -I"$usb/host/Sm8750UsbHost" -I"$usb/Sm8750Dwc3" -I"$src/drivers/soc/power/Sm8750Power" "$t" -o "$out/test"
    "$out/test"
done
