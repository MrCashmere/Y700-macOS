#!/bin/bash
# SPDX-License-Identifier: LicenseRef-MITNC-1.0
set -euo pipefail
cd "$(dirname "$0")"
d=$(mktemp -d)
trap 'rm -rf -- "$d"' EXIT
s=../y700-macos/drivers/soc/sensors/Sm8750Sensors
../../bin/python3 -B -c 'import sys, additions as a; a.hall(a.Path(sys.argv[1]))' "$d"
flags=(-Wall -Wextra -Werror -fsanitize=address,undefined -fno-sanitize-recover=all -O1)
cc -std=c11 "${flags[@]}" -I"$d" -I. -I"$s" test_hall.c "$s"/Sensors{Pb,Ssc}.c -o "$d/hall"
"$d/hall"
sed 's|#include "../y700_av/backlight.cpp"|#include "TestBacklight.cpp"|' panel.cpp > "$d/TestPanel.cpp"
sed '/#include "bus.hpp"/d' ../y700_av/backlight.cpp > "$d/TestBacklight.cpp"
c++ -std=c++17 "${flags[@]}" -I"$d" -I. test_panel.cpp -o "$d/panel"
"$d/panel"
fat=../y700-macos/drivers/common/fat
../../bin/python3 -B "$s/../board-header.py" ../y700-macos/boards/erhai/board.toml "$d/ErhaiSensorsBoard.h"
cc -std=c11 "${flags[@]}" -I"$d" -I"$fat" -I"$s" test_pack.c "$s"/Sensors{Pack,Load}.c "$fat/FatVolume.c" -o "$d/pack"
"$d/pack" "${1:-../../peripheral-build/private/erhai-sensors.pack}"
