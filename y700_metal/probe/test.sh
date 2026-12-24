#!/bin/bash
# SPDX-License-Identifier: LicenseRef-MITNC-1.0
# CPU-only checks. Do not open a graphics client, even on a Y700.
set -euo pipefail
cd "$(dirname "$0")"
root=${1:-"$PWD/../native-metal/build/dist"}
root=$(cd "$root" && pwd -P)
bundle="$root/NativeAdrenoMetal.bundle"
air=${2:-"$root/a830_suite.metallib"}
if [[ $# == 0 ]]; then air="$PWD/../native-metal/build/suite/a830_suite.metallib"; fi
bash build.sh
sh run.sh selftest
test "$(shasum -a 256 "$air" | cut -d ' ' -f1)" = b82e93f7b1fba8a8d76f59335d4d4f5afb7cda8303718ec244ba3bd26e7005c6
sh run.sh "$bundle" "$air" load
negative() {
    local expected=$1 reason=$2 actual message
    shift 2
    if message=$("$@" 2>&1); then echo "负例意外通过" >&2; exit 1; else actual=$?; fi
    [[ $actual == "$expected" && "$message" == *"$reason"* ]] || { echo "$message" >&2; exit 1; }
    echo "通过 负例 $reason"
}
old="$PWD/../../../integration/native-metal/g3-g5/g7/G7/NativeAdrenoMetal.bundle"
if [[ -d "$old" ]]; then negative 1 '不是 Y700 OP1 直连插件' sh run.sh "$old" "$air" load; fi
g8="$PWD/../../../metal-lab/native-metal/build/dist/NativeAdrenoMetal.bundle"
if [[ -d "$g8" ]]; then negative 1 '不是 Y700 OP1 直连插件' sh run.sh "$g8" "$air" load; fi
g9="$PWD/../../../metal-g9/native-metal/build/dist/NativeAdrenoMetal.bundle"
if [[ -d "$g9" ]]; then negative 1 '不是 Y700 OP1 直连插件' sh run.sh "$g9" "$air" load; fi
negative 2 '绝对路径' sh run.sh relative "$air" load
negative 2 '未知模式' sh run.sh "$bundle" "$air" invalid
negative 1 '拒绝强制发布' env NATIVE_ADRENO_METAL_FORCE_PUBLISH=1 sh run.sh "$bundle" "$air" load
d=$(mktemp -d "$PWD/out/negative.XXXXXXXX")
trap 'rm -rf -- "$d"' EXIT
bad="$d/NativeAdrenoMetal.bundle"
mkdir -p "$bad/Contents/MacOS"
printf 'invalid' >"$bad/Contents/MacOS/NativeAdrenoMetal"
negative 1 '文件缺失' sh run.sh "$bad" "$air" load
printf '%064d\n' 0 >"$d/NativeAdrenoMetal.publish"
negative 1 'SHA-256 不符' sh run.sh "$bad" "$air" load
shasum -a 256 "$bad/Contents/MacOS/NativeAdrenoMetal" | cut -d ' ' -f1 >"$d/NativeAdrenoMetal.publish"
negative 1 '插件文件过短' sh run.sh "$bad" "$air" load

g10="$PWD/../../../metal-g10/native-metal/build/dist/NativeAdrenoMetal.bundle"
if [[ -d "$g10" ]]; then negative 1 '不是 Y700 OP1 直连插件' sh run.sh "$g10" "$air" load; fi
for version in g11 g12; do
    prior="$PWD/../../../metal-$version/native-metal/build/dist/NativeAdrenoMetal.bundle"
    if [[ -d "$prior" ]]; then negative 1 '不是 Y700 OP1 直连插件' sh run.sh "$prior" "$air" load; fi
done
echo '离线检查通过，未提交 GPU 指令'
