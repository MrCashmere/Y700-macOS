#!/bin/bash
# SPDX-License-Identifier: LicenseRef-MITNC-1.0
# Implement only the two upstream camera recipes using the local macOS signer.
set -euo pipefail
[[ "$1" == sign && "$2" == --config-file && "$3" == /dev/null ]]
shift 3
identifier=()
if [[ "$1" == --binary-identifier ]]; then
    identifier=(--identifier "$2")
    shift 2
fi
[[ "$1" == --entitlements-xml-file && $# == 3 ]]
if [[ ${#identifier[@]} -gt 0 ]]; then
    /usr/bin/codesign --sign - --force --timestamp=none "${identifier[@]}" --entitlements "$2" "$3"
else
    /usr/bin/codesign --sign - --force --timestamp=none --entitlements "$2" "$3"
fi
/usr/bin/codesign --verify --strict "$3"
