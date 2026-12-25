#!/bin/bash
# SPDX-License-Identifier: LicenseRef-MITNC-1.0
set -euo pipefail
here=$(cd "$(dirname "$0")" && pwd)
[[ $# -ge 1 && "$1" == /* && ( $# == 1 || ( $# == 2 && "$2" == --calibrated ) ) ]] || { echo "Usage: bash build.sh /absolute/fresh/output [--calibrated]" >&2; exit 2; }
out="$1"
repo="$here/../y700-macos"
if [[ -x "$here/../../bin/python3" ]]; then python="$here/../../bin/python3"; else python=python3; fi
export PYTHONDONTWRITEBYTECODE=1
"$python" "$here/stage.py" "$@"
export SDK="$(xcrun --show-sdk-path)" CC="$(xcrun -f clang)" LD="$(xcrun -f ld)"
export SIGNER="$here/sign.sh"
d="$repo/drivers"
cam="$out/src/drivers/soc/camera"
k="$out/native-kexts/Sm8750Camera"
flags=(
  -target arm64e-apple-ios26.0 -isysroot "$SDK" -nostdinc++ -std=c++20 -fapple-kext -fno-c++-static-destructors -UTARGET_OS_IPHONE -DTARGET_OS_IPHONE=0
  -isystem "$SDK/System/Library/Frameworks/Kernel.framework/Headers"
  -DKERNEL -DKERNEL_PRIVATE -D__APPLE_API_PRIVATE -D__APPLE_API_UNSTABLE -DKERNEL_EXTENSION -DAPPLE
  -ffreestanding -fno-exceptions -fno-rtti -fno-jump-tables -fno-common -O2
  -mno-red-zone -ffixed-x18 -mgeneral-regs-only
  -Wno-incompatible-sysroot -Wall -Wextra -Werror -Wno-unused-parameter
  -Wno-missing-designated-field-initializers -Wno-deprecated-enum-enum-conversion
  -Wno-unnecessary-virtual-specifier -Wframe-larger-than=6144 -fstack-usage
  -I"$cam" -I"$d/common/include" -I"$d/common/rpmh" -I"$d/common/smmu" -I"$d/common/log"
  -I"$d/soc/power/Sm8750Power" '-DSM8750_KEXT_NAME="Camera"' -UTARGET_OS_OSX -DTARGET_OS_OSX=1
)
for source in "$cam/Sm8750Camera.cpp" "$d/common/kext/NativeKextGlue.cpp"; do
    obj=$(basename "$source" .cpp)
    "${KERNEL_CXX:-/usr/bin/clang++}" "${flags[@]}" -c "$source" -o "$k/$obj.o"
done
for part in camera camera-extension; do
    "$python" "$out/src/userland/$part/build.py" "$out"
done
echo "Built arm64e Elden camera, ABI 2 app, CLI and dual CoreMediaIO devices in $out"
