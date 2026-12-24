#!/bin/bash
# SPDX-License-Identifier: LicenseRef-MITNC-1.0
set -euo pipefail
cd "$(dirname "$0")/native-metal"
if [[ -x ../../../bin/python3 ]]; then export PATH="$PWD/../../../bin:$PATH"; fi
export CARGO_PROFILE_DEV_OPT_LEVEL=2 CARGO_NET_OFFLINE=true CARGO_BUILD_JOBS=3
export CARGO_TARGET_DIR="$PWD/target"
export NM_MESA_SRC="$PWD/build/mesa-arm64e/src" NM_MESA_BUILD="$PWD/build/mesa-host/build"
"${PYTHON:-python3}" -B tools/run_objc_tests.py
