#!/usr/bin/env bash
# SPDX-License-Identifier: BSD-2-Clause-Patent
# WSL AOSP, as root. Use the current Y700 object inputs, never restore a cached collection.
set -euo pipefail
D="$(cd "$(dirname "$0")" && pwd)"
R="$D/../y700-macos"
S=/root/y700-combined
B=/root/y700-build
mkdir -p "$S/driver-inputs" "$S/desktop/volumes"
export Y700_PROJECT="$(cd "$D/.." && pwd)"
cd "$S"
cp -a "$B"/{builder,native-kexts,persistent-kexts,boot-inputs,erhai-esp.fd} .
cp "$B"/driver-inputs/desktop_collection.bin driver-inputs/
cp "$B"/desktop/volumes/inventory.json desktop/volumes/
export PYTHONDONTWRITEBYTECODE=1
python3 "$D/overlay.py"
python3 "$D/test.py"
python3 "$R"/tools/build-support/collection.py "$S" --persistent-data > relink.log 2>&1 || { tail -14 relink.log; tail -10 collection-persistent.log; exit 1; }
cd "$B"
export APFS_PREBUILT_DIR=/root/y700-build/prebuilt-host-tools PYTHONDONTWRITEBYTECODE=1
python3 - <<'PY'
from pathlib import Path
import runpy,os
s=Path('/root/y700-combined')
repo=Path(os.environ['Y700_PROJECT'])/'y700-macos'
build=runpy.run_path(str(repo/'tools/build'))
vol=Path.cwd()/'desktop/volumes'
build['pack_boot'](s,repo.parent/'inputs',vol/'scratch-disk.img',vol/'graphics.trustcache',persistent=True,esp=True,reset_after=0,root_image=vol/'disk.img',project=vol/'scratch-project.img')
PY
cd "$S"
cmp "$B/boot-esp-persistent.img" boot-esp-persistent.img
python3 "$Y700_PROJECT/analysis_y700/verify_touch.py" BOOT.BIN
sha256sum BOOT.BIN
