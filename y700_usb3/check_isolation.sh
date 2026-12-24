#!/bin/bash
# SPDX-License-Identifier: BSD-2-Clause-Patent
# Run the existing DP and dual-port suites in disposable directories.
set -euo pipefail
cd "$(dirname "$0")/.."
export PYTHONDONTWRITEBYTECODE=1
bash y700_dp/test.sh
bash y700_dual/test_pan.sh
bash y700_dual/test_loan.sh
bash y700_dual/test_ptn.sh
../bin/python3 -B - <<'PY'
import os
from pathlib import Path
import runpy
import sys
import tempfile

sys.path.insert(0, str(Path('y700_dual').resolve()))
os.environ['PATH'] = str(Path('../bin').resolve()) + os.pathsep + os.environ['PATH']
import overlay

# Only prepare the temporary contract header and dual.c test object.
# Never invoke overlay.host() or either package builder.
with tempfile.TemporaryDirectory() as tmp:
    overlay.WORK = overlay.POWER = overlay.KEXT = Path(tmp)
    overlay.prepare()
    runpy.run_path('y700_dual/test.py')
PY
echo "Existing DP and dual-port regressions passed"
