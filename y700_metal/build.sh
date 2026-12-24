#!/bin/bash
# SPDX-License-Identifier: LicenseRef-MITNC-1.0
set -euo pipefail
umask 077
root="$(cd "$(dirname "$0")" && pwd)"
cd "$root/native-metal"
export PATH="$root/../../bin:$PATH"
export CARGO_NET_OFFLINE=true
export CARGO_PROFILE_RELEASE_LTO=off CARGO_PROFILE_RELEASE_CODEGEN_UNITS=1
export PYTHONDONTWRITEBYTECODE=1
mkdir -p "$root/logs"
py="${PYTHON:-$(command -v python3)}"
"$py" -B ../driver.py check
case "$1" in
arm64e) work=arm64e-full; out=dist; mesa=mesa-arm64e; set -- arm64e ;;
arm64) work=host-full; out=host-dist; mesa=mesa-host
    cargo build --locked --offline --release -p native-metal-v2-ffi --target-dir build/rust-host > "$root/logs/rust-host.log" 2>&1
    set -- arm64 --ffi-lib build/rust-host/release/libnative_metal_v2_ffi.a ;;
*) exit 2;;
esac
source "$root/native-build-env.sh"
log="$root/logs/bundle-$1.log"
"$py" -B ../build_bundle.py --target "$@" --work "build/$work" --output "build/$out" --mesa-src build/mesa-arm64e/src --mesa-build "build/$mesa/build" --jobs "${JOBS:-4}" > "$log" 2>&1 || { grep -m8 -E 'error|Error' "$log" | cut -c1-240; exit 1; }
tail -3 "$log"
