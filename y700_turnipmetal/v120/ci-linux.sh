#!/usr/bin/env bash
# SPDX-License-Identifier: LicenseRef-MITNC-1.1
# Inside Debian 13, after official installation of the toolchain; jobs=3.
set -euo pipefail
test "$(git status --porcelain --untracked-files=all)" = ""
here=$(pwd); target=$(realpath -m "$1"); [[ ! -e "$target" && "$target" != "$here" && "$target" != "$here/"* ]]; mkdir -p "$target/inputs"
fetch() {
  local path="$target/inputs/$1" url="$2" sha="$3"
  git init -q "$path"
  git -C "$path" -c credential.helper= -c core.hooksPath=/dev/null fetch --no-tags --depth=1 "$url" "$sha"
  [[ $(git -C "$path" rev-parse 'FETCH_HEAD^{commit}') = "$sha" ]]
  git -C "$path" checkout -q --detach "$sha"
}
fetch system https://github.com/yzddmr6/onepluspad-2pro-macos.git f54fbf6c57a8a744725562eb211d82712d6c9869
fetch graphics https://github.com/yzddmr6/TurnipMetal.git 13d1782c909ceb9c2be45ab45d6e3fd8f5826193
fetch mesa https://gitlab.freedesktop.org/mesa/mesa.git 410402205e4a54f6b596f30afbfa48903b2a574b
# From here on no git network, device operations, signing or target I/O.
export PYTHONDONTWRITEBYTECODE=1 GIT_NO_LAZY_FETCH=1 GIT_ALLOW_PROTOCOL='' GIT_TERMINAL_PROMPT=0
export ASAN_OPTIONS=detect_leaks=1:halt_on_error=1 UBSAN_OPTIONS=halt_on_error=1 LP_NATIVE_VECTOR_WIDTH=256 JOBS=3
python3 -Bu y700_turnipmetal/lab.py --tm120 virt host --system "$target/inputs/system" --out "$target/virt"
python3 -Bu y700_turnipmetal/lab.py --tm120 gpu --system "$target/inputs/system" --graphics "$target/inputs/graphics" --clang /usr/bin/clang-21 --out "$target/gpu"
python3 -Bu y700_turnipmetal/v120/module_receipts.py --hosted --virt "$target/virt" --gpu "$target/gpu" --out "$target/module-verification.json"
python3 -Bu y700_turnipmetal/lab.py --tm120 bugs --system "$target/inputs/system" --graphics "$target/inputs/graphics" --mesa "$target/inputs/mesa" --out "$target/run" --llvm /usr/lib/llvm-21
