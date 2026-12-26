#!/bin/bash
# SPDX-License-Identifier: LicenseRef-MITNC-1.0
set -euo pipefail
[[ ( $# == 1 || ( ( $# == 2 || ( $# == 3 && "$3" == --dock-sleep ) ) && "$2" == /* ) ) && "$1" == /* ]] || { echo "usage: bash build.sh /absolute/output [turnipmetal-source [--dock-sleep]]" >&2; exit 2; }
dest="$1"
cd "$(dirname "$0")"
export PYTHONDONTWRITEBYTECODE=1
export PATH="$PWD/../../bin:$(xcode-select -p)/usr/bin:$PATH"
sdk="${Y700_SDK:-/Library/Developer/CommandLineTools/SDKs/MacOSX26.5.sdk}"
inc="$sdk/System/Library/Frameworks/Kernel.framework/Headers"
[[ -f "$inc/IOKit/IOService.h" ]] || { echo 'Set Y700_SDK to the MacOSX 26.5 SDK' >&2; exit 1; }
work=$(mktemp -d /private/tmp/y700-display.XXXXXX)
trap 'rm -rf "$work"' EXIT
dock="$PWD/../y700_usb3"
python3 "$dock/coexist/qhd240/dsc8/prepare.py" "$work"
python3 live.py "$work"
upstream="$PWD/../y700-macos"
python3 "$upstream/drivers/soc/usb/host/board-header.py" "$upstream/boards/erhai/board.toml" "$work/ErhaiUsbHostBoard.h"
src="$work/drivers/soc"
dp="$src/dp"
gop="$src/display/NativeGopDisplay"
python3 "$upstream/tools/build-support/kc/gen-iomfb-abi.py" ../../work/driver-inputs/desktop_collection.bin "$work/IOMobileFramebufferABI.h"
flags=(-target arm64e-apple-macosx26.0 -std=c++20 -mkernel -fapple-kext -fno-c++-static-destructors
    -fstack-usage -ffreestanding -fno-exceptions -fno-rtti -mno-red-zone -ffixed-x18
    -fno-jump-tables -mgeneral-regs-only -fno-builtin -DKERNEL -DKERNEL_BUILD -D__APPLE_API_PRIVATE
    -D__APPLE_API_UNSTABLE -D__APPLE_API_OBSOLETE -D__APPLE_API_EVOLVING -isystem "$inc"
    -include "$PWD/KernelTarget.h" -I"$upstream/drivers/common/include" -I"$dp" -I"$gop" -I"$work" -O2
    -I"$upstream/drivers/soc/usb/Sm8750Dwc3" -DNATIVE_GOP_IOMFB_ABI=2 -I"$src/display" -I"$upstream/userland/gop-shot"
    -I"$PWD" -I"$dock/coexist" -I"$dock" -I"$dock/dp_audio"
    -I"$upstream/drivers/soc/usb/host/Sm8750UsbHost" -I"$upstream/drivers/common/smmu"
    -I"$upstream/drivers/soc/power/Sm8750Power" -I"$upstream/drivers/common/log" -I"$upstream/drivers/soc/frametrace" -I"$upstream/drivers/soc/gpu")
if [[ $# -ge 2 ]]; then
    lab="$PWD/../y700_turnipmetal"
    python3 "$lab/display.py" "$work" "$2"
    cp "$2/drivers/soc/gpu/GpuFrame.h" "$2/drivers/common/include/SurfacePixels.h" "$work/"
    flags+=(-I"$lab" -Wno-invalid-offsetof)
    /usr/bin/clang++ -I"$upstream/drivers/soc/display/NativeGopDisplay" -I"$upstream/drivers/soc/display" \
        "${flags[@]}" '-DSM8750_KEXT_NAME="NativeGopDisplay"' -c "$work/Internal.cpp" -o "$work/NativeGopDisplay.o"
    cp "$2/drivers/soc/display/Sm8750Dpu/DpuUbwc.h" "$upstream/drivers/soc/display/Sm8750Dpu/DpuHw.h" "$work/"
    flags+=(-DY700_TURNIP_DP)
    if [[ $# == 3 ]]; then flags+=(-DY700_DOCK_SLEEP); fi
    python3 "$lab/external.py" "$work"
else
    # The single-argument I comparison runs before any TurnipMetal replacement.
    python3 "$src/display/dpu/board-header.py" "$upstream/boards/erhai/board.toml" "$work/ErhaiDpuBoard.h"
fi
for unit in Sm8750Dp Sm8750DpBridge Sm8750DpOut; do
    /usr/bin/clang++ "${flags[@]}" -c "$dp/$unit.cpp" -o "$work/$unit.o"
done
/usr/bin/clang++ "${flags[@]}" -DNativeGopDisplay=Y700ExternalDisplay '-DSM8750_KEXT_NAME="Y700DP"' \
    -c "$gop/NativeGopDisplay.cpp" -o "$work/Y700ExternalDisplay.o"
mkdir -p "$dest"
if [[ $# -ge 2 ]]; then cp "$work/ErhaiDpuBoard.h" "$dest/"; fi
cp "$work"/*.su "$dest/"
cp "$work"/*.o "$dp"/Sm8750Dp.json "$work"/Y700ExternalDisplay.json "$dest/"
file "$dest"/{Sm8750Dp,Sm8750DpBridge,Sm8750DpOut,Y700ExternalDisplay}.o
