#!/usr/bin/env bash
# SPDX-License-Identifier: BSD-2-Clause-Patent
# Offline host checks. No ROM, macOS image, USB connection or root required.
set -euo pipefail
cd "$(dirname "$0")"
export PYTHONDONTWRITEBYTECODE=1
tmp="$(mktemp -d)"
trap 'rm -rf -- "$tmp"' EXIT
bash -n build_y700_boot.sh
bash -n y700_dual/build.sh
python3 -B y700_peripherals/test_release.py
python3 -B y700_peripherals/usb_accessories.py
python3 - "$tmp" <<'PY'
import ast, json, pathlib, statistics, sys
tmp = pathlib.Path(sys.argv[1])
for folder in ('.','analysis_y700','y700_input','y700_display','y700_dual','y700_av','Y700Keyboard',
               'y700_power','y700_native','y700_builtin','y700_status','y700_refresh','y700_sdhc'):
    for src in pathlib.Path(folder).glob('*.py'):
        ast.parse(src.read_text(), filename=str(src))
sys.path.insert(0, 'y700_dual')
import overlay
overlay.WORK = tmp
overlay.POWER = tmp
overlay.prepare()
import runpy
runpy.run_path('y700_dual/test.py')
records=[]
for i in range(1,4):
    report = pathlib.Path(f'y700_display/final-{i}.txt').read_text()
    stats = json.loads(report[report.index('{'):report.rindex('}')+1])
    assert stats['shown_frames'] == stats['flipped_frames'] and stats['copied_frames'] == 0
    records.append(stats['avg_fps'])
print(f'Display traces: mean {statistics.mean(records):.3f} FPS')
PY
python3 y700-macos/drivers/soc/display/dpu/board-header.py y700-macos/boards/erhai/board.toml "$tmp/ErhaiDpuBoard.h"
c++ -std=c++17 -DHOST_TEST -I"$tmp" -Iy700-macos/drivers/soc/display/Sm8750Dpu y700_display/board.cpp -o "$tmp/display"
"$tmp/display"
cc -std=c11 -Wall -Wextra -Werror Y700Keyboard/test_keys.c -o "$tmp/keys"
"$tmp/keys"
cc -std=c11 -Wall -Wextra -Werror -O2 -fsanitize=undefined -fno-sanitize-recover=undefined \
    y700_peripherals/test_mirror.c -o "$tmp/mirror"
"$tmp/mirror"

# Exercise the freestanding overlays with mock devices and the production headers.
cpp=(c++ -std=c++17 -O2 -Wall -Wextra -Werror -fsanitize=undefined -fno-sanitize-recover=undefined)
"${cpp[@]}" -Iy700-macos/drivers/common/policy/Sm8750Policy y700_power/test.cpp -o "$tmp/power"
"$tmp/power"
python3 y700-macos/drivers/board/erhai/touch/board-header.py y700-macos/boards/erhai/board.toml "$tmp/TouchBoard.h"
for test in y700_native/test.cpp y700_native/test_geometry.cpp y700_native/test_integration.cpp y700_builtin/test.cpp; do
    "${cpp[@]}" -DY700_BUILTIN -I"$tmp" -Iy700_native -Iy700_builtin "$test" -o "$tmp/touch"
    "$tmp/touch"
done
"${cpp[@]}" y700_refresh/test_refresh.cpp -o "$tmp/refresh"
"$tmp/refresh"
"${cpp[@]}" y700_refresh/test_switch.cpp -o "$tmp/switch"
"$tmp/switch"
"${cpp[@]}" y700_sdhc/test_sdhc.cpp -o "$tmp/sdhc"
"$tmp/sdhc"
# Host mocks export C names even on Darwin. Keep production asm labels intact.
sed 's/^#ifdef __APPLE__$/#if 0/' y700_sdhc/aks_unlock.cpp > "$tmp/aks_host.cpp"
"${cpp[@]}" y700_sdhc/test_aks.cpp "$tmp/aks_host.cpp" -o "$tmp/aks"
"$tmp/aks"
"${cpp[@]}" y700_sdhc/test_torch.cpp y700_sdhc/torch_priv.cpp -o "$tmp/torch"
"$tmp/torch"
python3 y700_sdhc/make_y700_sensor_pack.py --help >/dev/null

menu=y700-macos/userland/menubar
for name in format version charge; do
    cc -std=c11 -Wall -Wextra -Werror -I"$menu" "$menu/tests/${name}_test.c" -lm -o "$tmp/$name"
done
"$tmp/format"
"$tmp/version"
"$tmp/charge" y700_status/{charge,second,meter,final-meter}.txt
python3 "$menu/tests/localization_test.py"
python3 -B UniToolKit/test_unitoolkit.py
