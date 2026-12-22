#!/usr/bin/env bash
set -euo pipefail

export Y700_PROJECT="$(cd "$(dirname "$0")" && pwd)"
REPO="$Y700_PROJECT/y700-macos"
INPUTS="$Y700_PROJECT/inputs"
OUT="$Y700_PROJECT/out/boot"
FW_WORK="$(mktemp -d)/uefi"
mkdir -p "$INPUTS/git/uefi" "$OUT"

echo "=== 1. Check erhai-memory.py with Y700 board.toml & live.dtb ==="
python3 - <<'PY'
import importlib.util
from pathlib import Path
import os
base = Path(os.environ["Y700_PROJECT"])
spec = importlib.util.spec_from_file_location("em", base/"y700-macos/tools/erhai-memory.py")
em = importlib.util.module_from_spec(spec)
spec.loader.exec_module(em)
res = em.extract(base / "device_info/live.dtb")
print("erhai-memory OK! banks:", len(res["banks"]), "granted:", len(res["granted"]), "reserved:", len(res["reserved"]))
PY

echo "=== 2. Build Stage 0 ==="
make -C "$REPO/boot/stage0" OUT="$OUT/stage0" all
cp "$OUT/stage0/stage0.bin" "$OUT/stage0.bin"
ls -lh "$OUT/stage0.bin"

echo "=== 3. Fetch pinned UEFI / UniXNU / Ext4 git commits ==="
python3 - <<'PY'
import subprocess, tomllib
from pathlib import Path
import os
base = Path(os.environ["Y700_PROJECT"])

repo = base / "y700-macos"
inputs = base / "inputs/git"
lock = tomllib.loads((repo / "pins/firmware.lock.toml").read_text())

def fetch_commit(dest: Path, url: str, commit: str):
    if (dest / ".git").exists():
        r = subprocess.run(["git", "-C", str(dest), "cat-file", "-e", commit + "^{commit}"], stderr=subprocess.DEVNULL)
        if r.returncode == 0:
            print(f"  CACHED: {dest} ({commit[:10]})")
            return
    dest.mkdir(parents=True, exist_ok=True)
    if not (dest / ".git").exists():
        subprocess.run(["git", "init", "-q", str(dest)], check=True)
    print(f"  FETCH:  {url} @ {commit[:10]} -> {dest}")
    subprocess.run(["git", "-C", str(dest), "fetch", "--depth=1", url, commit], check=True)

for tree in lock["tree"]:
    fetch_commit(inputs / "uefi" / tree["path"], tree["url"], tree["commit"])
fetch_commit(inputs / "UniXNU", lock["unixnu"]["url"], lock["unixnu"]["commit"])
fetch_commit(inputs / "ext4", lock["ext4"]["url"], lock["ext4"]["commit"])
PY

echo "=== 4. Stage UEFI source tree on native ext4 ($FW_WORK) ==="
python3 "$REPO/tools/fw-prepare-diagnostic.py" \
  --uefi "$INPUTS/git/uefi" \
  --unixnu "$INPUTS/git/UniXNU" \
  --ext4 "$INPUTS/git/ext4" \
  --secpart "$REPO/firmware/vendor/erhai/SecParti.cfg" \
  --output "$FW_WORK"

python3 "$REPO/tools/boot-stage-darwin.py" "$FW_WORK" \
  --board-config "$REPO/boards/erhai/board.toml" \
  --esp-name "macos_esp"

python3 "$REPO/tools/uefi-ufs-stage.py" \
  --tree "$FW_WORK" \
  --esp-name "macos_esp" \
  --linux-rootfs-name "linux_rootfs"

echo "=== 5. Compile UEFI natively with CLANGPDB ==="
cd "$FW_WORK"
JOBS=12 bash "$REPO/tools/fw-compile-diagnostic.sh"

echo "=== 6. Copy built UEFI artifacts ==="
cp "$FW_WORK/Build/erhaiPkg/DEBUG_CLANGPDB/FV/SILICIUM_UEFI.fd" "$OUT/erhai-esp.fd"
cp "$FW_WORK/Build/erhaiPkg/DEBUG_CLANGPDB/AARCH64/UniXNU.efi" "$OUT/UniXNU.efi"
cp "$FW_WORK/Build/erhaiPkg/DEBUG_CLANGPDB/AARCH64/Ext4Dxe.efi" "$OUT/Ext4Dxe.efi"
cp "$Y700_PROJECT/inspect_prebuilt/boot/boot-inputs/esp-shim.bin" "$OUT/esp-shim.bin"
ls -lh "$OUT/erhai-esp.fd" "$OUT/UniXNU.efi" "$OUT/Ext4Dxe.efi" "$OUT/stage0.bin" "$OUT/esp-shim.bin"
echo "=== BUILD Y700 BOOT COMPLETE ==="
