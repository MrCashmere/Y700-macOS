#!/bin/sh
# SPDX-License-Identifier: LicenseRef-MITNC-1.0
set -eu
here=$(CDPATH= cd -P "$(dirname "$0")" && pwd)
case "${1:-all}" in
  selftest) exec "$here/y700-system-probe" selftest ;;
  device|all|blit|compute|render|surface|compose|color|bc7) ;;
  *) echo '模式应为 selftest、device、blit、compute、render、surface、compose、color、bc7 或 all' >&2; exit 2 ;;
esac
exec "$here/y700-system-probe" /System/Library/Extensions/NativeAdrenoMetal.bundle "$here/a830_suite.metallib" "${1:-all}"
