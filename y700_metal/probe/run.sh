#!/bin/sh
# SPDX-License-Identifier: LicenseRef-MITNC-1.0
set -eu
here=$(CDPATH= cd -P "$(dirname "$0")" && pwd)
probe="$here/out/y700-metal-probe"
if [ ! -x "$probe" ]; then probe="$here/y700-metal-probe"; fi
if [ ! -x "$probe" ]; then echo "缺少 arm64e 探针，请先在构建机执行 bash build.sh" >&2; exit 2; fi
case $# in
    0|1)
        mode=${1:-all}
        if [ "$mode" = selftest ]; then exec "$probe" selftest; fi
        root=$here
        if [ ! -d "$root/NativeAdrenoMetal.bundle" ] && [ "${here##*/}" = probe ]; then root=$(dirname "$here"); fi
        set -- "$root/NativeAdrenoMetal.bundle" "$root/a830_suite.metallib" "$mode"
        ;;
    2) set -- "$1" "$2" all ;;
    3) ;;
    *) echo "用法：sh run.sh [模式] 或 sh run.sh /路径/NativeAdrenoMetal.bundle /路径/a830_suite.metallib [模式]" >&2; exit 2 ;;
esac
case "$1" in /*) ;; *) echo "插件必须使用绝对路径" >&2; exit 2 ;; esac
case "$2" in /*) ;; *) echo "AIR 必须使用绝对路径" >&2; exit 2 ;; esac
echo "Y700 独立 Native Metal 验收，系统图形栈保持不变"
exec "$probe" "$1" "$2" "$3"
