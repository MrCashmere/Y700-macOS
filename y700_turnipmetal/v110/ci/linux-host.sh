#!/usr/bin/env bash
# SPDX-License-Identifier: LicenseRef-MITNC-1.0
# Standalone Linux CI entry point. Only pinned public sources and host fixtures.
set -euo pipefail
if [[ $# != 2 || "$1" != /* || "$2" != /* ]]; then
    echo "Usage: bash linux-host.sh ABSOLUTE_NEW_INPUT_DIRECTORY ABSOLUTE_NEW_REPORT_DIRECTORY" >&2
    exit 2
fi
if [[ "$(uname -s)" != Linux ]]; then
    echo "Linux is required; use the independent Darwin suite on macOS." >&2
    exit 2
fi
cd -- "$(dirname -- "${BASH_SOURCE[0]}")/../../.."
export CC="${CC:-gcc-14}" CXX="${CXX:-g++-14}"
export Y700_HOST_CC="${Y700_HOST_CC:-$CC}" Y700_HOST_CXX="${Y700_HOST_CXX:-$CXX}"
export PYTHONDONTWRITEBYTECODE=1 ASAN_OPTIONS=halt_on_error=1 UBSAN_OPTIONS=halt_on_error=1
for tool in "$CC" "$CXX" "$Y700_HOST_CC" "$Y700_HOST_CXX" python3 git; do
    "$tool" --version
done
# Preserve the complete legacy inventory even when its Darwin runtime is manual.
python3 -B y700_ci/test_inventory.py
PYTHONPATH=y700_ci python3 -B - <<'PYCODE'
import tomllib
from pathlib import Path
import inventory
import run

root = Path.cwd()
suites = tomllib.loads((root / inventory.MANIFEST).read_text())
names, _ = run.plan(suites)
result = inventory.audit(root, suites, inventory.BASE)
print(f"PASS preserved legacy plan: {len(names)} jobs; {len(result['owners'])} registered paths (inventory only)")
PYCODE
# Keep the network preparation and offline validation visibly separate; never
# reuse a report directory or downgrade the receipt on a missing input.
python3 -B y700_turnipmetal/v110/ci/host.py prepare --inputs "$1"
python3 -B y700_turnipmetal/v110/ci/host.py run --inputs "$1" --out "$2"
