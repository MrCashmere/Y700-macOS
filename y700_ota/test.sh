#!/bin/bash
# SPDX-License-Identifier: BSD-2-Clause-Patent
set -euo pipefail
here="$(cd "$(dirname "$0")" && pwd -P)"
temp="$(mktemp -d "${TMPDIR:-/tmp}/y700-ota-check.XXXXXX")"
trap 'rm -rf "$temp"' EXIT
bash "$here/build.sh" "$temp"
xcrun clang -std=c11 -O1 -Wall -Wextra -Werror -fsanitize=address,undefined -fno-sanitize-recover=all \
    "$here/../y700-macos/firmware/boot-manager/tests/test_boot_manager.c" -o "$temp/test-guard"
"$temp/test-guard"
echo "PASS UniXNU boot manager, failed primary and PREV lifecycle"
xcrun swiftc -swift-version 5 -O -warnings-as-errors -target arm64-apple-macos14.0 \
   -module-cache-path "${CLANG_MODULE_CACHE_PATH:-${TMPDIR:-/tmp}/y700-ota-swift-$(id -u)}" \
   -framework IOKit -framework CryptoKit -lz "$here/Bundle.swift" "$here/Transaction.swift" \
   "$here/Live.swift" "$here/StoreIdentity.swift" "$here/tests/Fixture.swift" "$here/tests/main.swift" -o "$temp/test"
"$temp/test" "$@"
for image in "$@"; do
    sha="$(shasum -a 256 "$image" | cut -d ' ' -f 1)"
    "$temp/y700-ota" verify-base "$image" --expected-sha256 "$sha"
    if "$temp/y700-ota" verify-base "$image" --expected-sha256 "$(printf '%064d' 0)" 2>/dev/null; then
        echo "wrong expected digest accepted" >&2
        exit 1
    fi
done
