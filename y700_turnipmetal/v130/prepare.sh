#!/usr/bin/env bash
# SPDX-License-Identifier: LicenseRef-MITNC-1.1
# Network only here. Acquire public fixed Git objects; no binaries, credentials or devices.
set -euo pipefail
[[ $# = 1 && "$1" = /* && ! -e "$1" && ! -L "$1" ]] || { echo 'Usage: bash prepare.sh /new/absolute/input-dir' >&2; exit 2; }
out=$1; mkdir -p -- "$out"
get() {
  local repo="$out/$1" url=$2 rev=$3
  git init -q "$repo"
  git -C "$repo" -c credential.helper= -c core.hooksPath=/dev/null fetch -q --no-tags --depth=1 "$url" "$rev"
  [[ $(git -C "$repo" rev-parse 'FETCH_HEAD^{commit}') = "$rev" ]]
  git -C "$repo" -c core.hooksPath=/dev/null checkout -q --detach "$rev"
}
get system https://github.com/yzddmr6/onepluspad-2pro-macos.git 58fbb28c3de8e10b79753f79461ecf30169f9f17
get graphics https://github.com/yzddmr6/TurnipMetal.git 59a4371f7d77ec0a1c6a22aea0a7f6aa04f89cd7
get mesa https://gitlab.freedesktop.org/mesa/mesa.git 410402205e4a54f6b596f30afbfa48903b2a574b
get legacy https://github.com/yzddmr6/onepluspad-2pro-macos.git c5dee36fa8637bc6b558168fc0609f5ae8750547
get elden https://github.com/chenyuhao0628/legion-y700-gen4-macos.git 7852d821cf7c3cbd8ce0e70f8d89fdf22c5aaf76
