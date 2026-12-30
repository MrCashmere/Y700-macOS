#!/usr/bin/env bash
# SPDX-License-Identifier: LicenseRef-MITNC-1.1
# Usage: bash replay_host.sh /absolute/pinned_inputs /absolute/NEW_results exact_SHA exact_TREE
set -euo pipefail
ROOT=$(git -C "$(dirname "$0")" rev-parse --show-toplevel)
cd "$ROOT"
I=$(realpath "$1"); O=$(realpath -m "$2"); SHA=$3; TREE=$4
[[ "$I" != "$O" && "$O" != "$I/"* && "$O" != "$ROOT" && "$O" != "$ROOT/"* && ! -e "$O" ]]
[[ "$(git rev-parse HEAD)" == "$SHA" && "$(git rev-parse HEAD^{tree})" == "$TREE" && -z "$(git status --porcelain --untracked-files=all)" ]]
export CC=gcc CXX=g++ Y700_HOST_CC=gcc Y700_HOST_CXX=g++ PYTHONDONTWRITEBYTECODE=1
export ASAN_OPTIONS=detect_leaks=0:halt_on_error=1 UBSAN_OPTIONS=halt_on_error=1
export GIT_NO_LAZY_FETCH=1 GIT_ALLOW_PROTOCOL='' GIT_TERMINAL_PROMPT=0
mkdir -p "$O"
printf '%s\n%s\n' "$SHA" "$TREE" > "$O/identity.log"
python3 -B y700_turnipmetal/v110/ci/host.py check --inputs "$I" > "$O/pins.log" 2>&1
python3 -B - "$O" > "$O/inventory-negative.log" <<'PYNEG'
from pathlib import Path
import shutil, sys, tempfile
root=Path.cwd(); v=root/'y700_turnipmetal/v110'
sys.path.insert(0,str(v/'ci'));import host
assert host.discover()==len(host.PROGRAMS)
# Control uses only a disposable COPY of registered probe sources and one intentionally unregistered main.
with tempfile.TemporaryDirectory(dir=sys.argv[1]) as tmp:
    host.V110=Path(tmp)
    for name in host.PROGRAMS:
        p=host.V110/name;p.parent.mkdir(parents=True,exist_ok=True);shutil.copyfile(v/name,p)
    assert host.discover()==len(host.PROGRAMS)
    unexpected=host.V110/'extra-example.cpp';unexpected.write_text('int main() { return 0; }\n')
    try:host.discover()
    except ValueError as e:
        if 'extra-example.cpp' not in str(e):raise
    else:raise AssertionError('accepted an unregistered main')
print('PASS exact registered source count',len(host.PROGRAMS),'; extra unregistered probe independently rejected')
PYNEG
go=(python3 -B -u y700_turnipmetal/lab.py --tm110)
F="$O/full"
"${go[@]}" audit510 --system "$I/system110" --out "$O/new200" > "$O/new200.log" 2>&1 & p1=$!
"${go[@]}" audit310 --system "$I/system110" --out "$O/prev310" > "$O/prev310.log" 2>&1 & p2=$!
(cd UniToolKit && python3 -B -m unittest -v test_unitoolkit.CandidateStatusTests) > "$O/unitoolkit.log" 2>&1 & p3=$!
(gcc -Wall -Wextra -fsanitize=undefined -fno-sanitize-recover=all -std=c11 y700-macos/userland/bench/tests/test_bench_host.c -lm -o "$O/frame-bench-regression" && "$O/frame-bench-regression") > "$O/frame-bench-regression.log" 2>&1 & p4=$!
"${go[@]}" all --system101 "$I/system101" --system110 "$I/system110" --graphics101 "$I/graphics101" --graphics110 "$I/graphics110" --legacy "$I/legacy" --elden "$I/elden" --mesa "$I/mesa" --out "$F" > "$O/formal.log" 2>&1 & p5=$!
rc=0;for p in "$p1" "$p2" "$p3" "$p4" "$p5"; do wait "$p" || rc=1; done; [[ "$rc" == 0 ]]
python3 -B y700_turnipmetal/v110/ci/host.py receipt --report "$F/verification.json" --expect-commit "$SHA" --expect-tree "$TREE" > "$O/formal-receipt-check.log" 2>&1
cmp "$O/new200/owner/source/manifest.json" "$F/power/adsp-source/manifest.json"
cmp "$O/prev310/source/manifest.json" "$F/power/adsp-source/manifest.json"
"${go[@]}" selfcheck --stage "$F" --out "$O/ten" > "$O/ten.log" 2>&1 & p1=$!
"${go[@]}" audit100 --stage "$F" --out "$O/prev100" > "$O/prev100.log" 2>&1 & p2=$!
"${go[@]}" audit210 --stage "$F" --inputs "$I" --out "$O/prev210" > "$O/prev210.log" 2>&1 & p3=$!
rc=0;for p in "$p1" "$p2" "$p3"; do wait "$p" || rc=1; done; [[ "$rc" == 0 ]]
[[ "$(git rev-parse HEAD)" == "$SHA" && "$(git rev-parse HEAD^{tree})" == "$TREE" && -z "$(git status --porcelain --untracked-files=all)" ]]
echo 'All host suites ran on the pinned, clean checkout; inspect formal receipt for blocked lanes.'
