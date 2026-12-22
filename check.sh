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
python3 - "$tmp" <<'PY'
import ast, json, pathlib, statistics, sys
tmp = pathlib.Path(sys.argv[1])
for folder in ('.','analysis_y700','y700_input','y700_display','y700_dual','y700_av','Y700Keyboard'):
    for src in pathlib.Path(folder).glob('*.py'):
        ast.parse(src.read_text(), filename=str(src))
sys.path.insert(0, 'y700_dual')
import overlay
overlay.WORK = tmp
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
