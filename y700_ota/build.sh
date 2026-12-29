#!/bin/bash
# SPDX-License-Identifier: BSD-2-Clause-Patent
set -euo pipefail
if [[ $# != 1 || -z "$1" ]]; then
    echo "usage: bash y700_ota/build.sh OUTDIR" >&2
    exit 2
fi
mkdir -p "$1"
dest="$(cd "$1" && pwd -P)"
cd "$(dirname "$0")"
stage="$(mktemp -d "$dest/.ota-build.XXXXXX")"
trap 'rm -rf "$stage"' EXIT
xcrun swiftc -swift-version 5 -O -target arm64-apple-macos14.0 -warnings-as-errors \
    -module-cache-path "${CLANG_MODULE_CACHE_PATH:-${TMPDIR:-/tmp}/y700-ota-swift-$(id -u)}" \
    -framework IOKit -framework Foundation -framework CryptoKit -lz \
    Bundle.swift Transaction.swift Live.swift StoreIdentity.swift main.swift -o "$stage/y700-ota"
/usr/bin/codesign --force --sign - --identifier org.y700.ota --timestamp=none "$stage/y700-ota"
/usr/bin/codesign --verify --strict "$stage/y700-ota"
mv -f "$stage/y700-ota" "$dest/y700-ota"
cp ../LICENSES/legion-y700-gen4-macos.txt "$dest/y700-ota-LICENSE.txt"
