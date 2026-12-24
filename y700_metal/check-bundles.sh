#!/bin/bash
# SPDX-License-Identifier: LicenseRef-MITNC-1.0
set -euo pipefail
cd "$(dirname "$0")/native-metal"
if [[ -x ../../../bin/python3 ]]; then export PATH="$PWD/../../../bin:$PATH"; fi
bash ../probes.sh
out=$(mktemp -d /private/tmp/Y700-OP1.XXXXXXXX)
trap 'rm -rf -- "$out"' EXIT
for arch in arm64 arm64e; do
    dist=dist
    if [[ "$arch" == arm64 ]]; then dist=host-dist; fi
    bundle=$PWD/build/$dist/NativeAdrenoMetal.bundle
    plugin=$bundle/Contents/MacOS/NativeAdrenoMetal
    codesign --verify --deep --strict "$bundle"
    test "$(lipo -archs "$plugin")" = "$arch"
    test "$(shasum -a 256 "$plugin" | cut -d ' ' -f1)" = "$(cat "$PWD/build/$dist/NativeAdrenoMetal.publish")"
    otool -L "$plugin" > "../logs/libs-$arch.log"
    nm -g "$plugin" > "../logs/symbols-$arch.log"
    if grep -iE 'turnip|libvulkan|metal2vulkan|libllvm' "../logs/libs-$arch.log" ||
       grep -E ' (_vk[A-Z]|_tu_|_LLVM|_nm_v2_host_test_|_nm_v2_create_host_test_device)' "../logs/symbols-$arch.log"; then exit 1; fi
    mkdir "$out/$arch"
    "build/probes/g5-$arch" "$bundle" suite "$PWD/build/suite/a830_suite.metallib" "$out/$arch"
done
diff -rq "$out/arm64" "$out/arm64e"
"${PYTHON:-python3}" -B - "$out/arm64e" <<'PY'
from pathlib import Path
import hashlib,json,sys
d=Path(sys.argv[1])
result={p.name:hashlib.sha256(p.read_bytes()).hexdigest() for p in d.glob('*.bin')}
assert len(result)==7
assert hashlib.sha256(Path("build/suite/a830_suite.metallib").read_bytes()).hexdigest()=="b82e93f7b1fba8a8d76f59335d4d4f5afb7cda8303718ec244ba3bd26e7005c6"
diff=__import__('subprocess').check_output(['git','diff','--binary','HEAD'])
for dist in ('dist','host-dist'):
    meta=json.loads(Path('build',dist,'NativeAdrenoMetal.bundle/Contents/Resources/gpu-build.json').read_text())
    assert meta['patch_sha256']==hashlib.sha256(diff).hexdigest()
out=Path('../ir3.json')
if out.exists():
    assert result==json.loads(out.read_bytes())
else:
    out.write_text(json.dumps(result,sort_keys=True,indent=2)+'\n')
print('PASS dual-architecture A830 IR3, 7/7 match including YCbCr vertex and fragment')
PY
"${PYTHON:-python3}" -B ../display.py
