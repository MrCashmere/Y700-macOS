#!/bin/bash
# SPDX-License-Identifier: BSD-2-Clause-Patent
set -euo pipefail
cd "$(dirname "$0")"
export PYTHONDONTWRITEBYTECODE=1
root="$PWD/../.."
src="$root/y700-macos"
usb="$src/drivers/soc/usb"
tools="$root/../bin"
work="$root/../work"
audio="$src/drivers/soc/audio/Sm8750Audio"
export PATH="$tools:$PATH"
out=$(mktemp -d)
trap 'rm -rf "$out"' EXIT
python3 -B bridge.py "$out"
dp="$out/drivers/soc/dp"
gop="$out/drivers/soc/display/NativeGopDisplay"
python3 -B "$usb/host/board-header.py" "$src/boards/erhai/board.toml" "$out/ErhaiUsbHostBoard.h"
python3 -B ../dp_audio/stock_dp.py --out "$out/DpGraph.inc"
if [[ ! -f ../stock_phy.inc ]]; then python3 -B ../stock_phy.py; fi
echo '01f21ebd0ee602d02e178b476b184efdc330785f37de60cb45f2c88c2ce3b9e2  ../stock_phy.inc' | shasum -a 256 --check
inc=(-I. -I.. -I"$out" -I"$dp" -I"$gop" -I"$work" -I"$audio" -I"$audio/.."
    -I"$src/drivers/common/include" -I"$src/drivers/common/smmu" -I"$usb/host/Sm8750UsbHost"
    -I"$usb/Sm8750Dwc3" -I"$src/drivers/soc/power/Sm8750Power")
sdk="${Y700_SDK:-$(xcrun --show-sdk-path)}"
kernel=(-target arm64e-apple-macosx26.0 -std=c++20 -mkernel -fapple-kext -fno-c++-static-destructors
    -ffreestanding -fno-exceptions -fno-rtti -mno-red-zone -ffixed-x18 -fno-jump-tables
    -mgeneral-regs-only -fno-builtin -DKERNEL -DKERNEL_BUILD -D__APPLE_API_PRIVATE
    -D__APPLE_API_UNSTABLE -D__APPLE_API_OBSOLETE -D__APPLE_API_EVOLVING -O2
    -isystem "$sdk/System/Library/Frameworks/Kernel.framework/Headers"
    -include "$root/y700_dp/KernelTarget.h" -I"$src/drivers/common/log")
for unit in "$dp/Sm8750DpBridge" arm ../dp_audio/Graph; do
    /usr/bin/clang++ "${kernel[@]}" "${inc[@]}" -c "$unit.cpp" -o "$out/$(basename "$unit").o"
done
file "$out"/{Sm8750DpBridge,arm,Graph}.o
llvm-nm -C --defined-only "$out/arm.o" > "$out/methods"
for method in open display startUsb pollUsb startAudio nextAudio returnUsb close; do
    grep -Fq "y700dock::Dock<y700dock::Backend, sm8750dpbridge::DpBridge>::$method(" "$out/methods"
done
llvm-nm -u "$out/arm.o" > "$out/imports"
if grep -Ei 'y700_(dual|port_status|accessory_switch)|sm8750_port_events|y700_receive|___chkstk_darwin' "$out/imports"; then exit 1; fi
llvm-objdump -d "$out/arm.o" > "$out/arm.asm"
if grep -E '[[:space:]](br|blr)[[:space:]]+x[0-9]+' "$out/arm.asm"; then exit 1; fi
flags=(-O1 -Wall -Wextra -Werror -fsanitize=address,undefined -fno-sanitize-recover=all)
python3 -B model.py "$out"
for unit in "$work/AudioSequence" "$work/Sm8750AudioReach" "$audio/Sm8750Gpr"; do
    /usr/bin/clang -std=c11 "${flags[@]}" "${inc[@]}" -c "$unit.c" -o "$out/$(basename "$unit").c.o"
done
/usr/bin/clang++ -std=c++20 "${flags[@]}" "${inc[@]}" test.cpp sink.cpp ports.cpp ../dp_audio/Graph.cpp "$out"/*.c.o -o "$out/test"
"$out/test"
