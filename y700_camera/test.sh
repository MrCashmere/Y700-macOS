#!/bin/bash
# SPDX-License-Identifier: LicenseRef-MITNC-1.0
set -euo pipefail
cd "$(dirname "$0")"
out=$(mktemp -d "${TMPDIR:-/private/tmp}/y700-camera.XXXXXXXX")
trap 'rm -rf -- "$out"' EXIT
if [[ -x ../../bin/python3 ]]; then python=../../bin/python3; else python=python3; fi
export PYTHONDONTWRITEBYTECODE=1
bash build.sh "$out" "$@"
cam="$out/src/drivers/soc/camera"
common=../y700-macos/drivers/common
"$python" "$cam/tests/check-readonly.py"
"$python" model.py "$cam/tests/camera_host.cpp" "$out/model.h"
clang++ -std=c++20 -Wall -Wextra -Werror -O2 -I"$cam" -I"$out" \
    -I"$common/include" -I"$common/rpmh" host.cpp -o "$out/host"
"$out/host"
ext="$out/src/userland/camera-extension"
if [[ ${1:-} == --calibrated ]]; then
    clang++ -std=c++20 -Wall -Wextra -Werror -O1 -fsanitize=address,undefined -fno-sanitize-recover=all \
        -I"$cam" -I"$ext" -I"$out" -I"$common/include" -I"$common/rpmh" \
        calibrated/test.cpp -o "$out/calibration"
    "$out/calibration"
    "$python" calibrated/test_cmio.py "$out"
    clang -fobjc-arc -fblocks -Wall -Wextra -Werror -O1 -fsanitize=address,undefined -fno-sanitize-recover=all \
        -I"$cam" -I"$out/src/userland/camera" calibrated/client_test.m \
        -framework AppKit -framework Foundation -o "$out/client"
    "$out/client"
fi
clang -Wall -Wextra -Werror -O2 -I"$ext" -I"$cam" "$ext/tests/isp_host.c" -o "$out/isp"
"$out/isp"
clang -Wall -Wextra -Werror -O2 -I"$ext" -I"$cam" frames.c -o "$out/frames"
"$out/frames"
"$python" audit.py "$out"
