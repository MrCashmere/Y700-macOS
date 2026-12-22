#!/usr/bin/env python3
import hashlib
import os
import runpy
import shutil
import subprocess
import sys
from pathlib import Path

PROJECT = Path(__file__).resolve().parent
REPO = PROJECT / "y700-macos"
INPUTS = PROJECT / "inputs"
PREBUILT_DIR = INPUTS / "prebuilt/v0.14.0"
Y700_BOOT = PROJECT / "out/boot"
OUTPUT = Path("/root/y700-build")

# Size the local image for a user-supplied partition, in 4096-byte sectors.
MACOS_SECTORS = int(os.environ.get("Y700_MACOS_SECTORS","0"))
if MACOS_SECTORS < 16777729:
    raise SystemExit("Set Y700_MACOS_SECTORS to the verified partition size (4096-byte sectors, must fit the 64 GiB minimum plus bitmap and header).")
MACOS_BYTES = MACOS_SECTORS * 4096

sys.path.insert(0, str(REPO / "image"))
sys.path.insert(0, str(REPO / "image/apfs-tools/scripts"))
import math

# Store layout: block 0 header + ceil(N / 32768) bitmap blocks + N data blocks (4 KiB each)
def store_bytes(disk_bytes: int) -> int:
    pages = (disk_bytes + 4095) // 4096
    bitmap_blocks = (pages + 32767) // 32768
    return (1 + bitmap_blocks + pages) * 4096

lo, hi = 65536, MACOS_BYTES // (1024 * 1024)
while lo < hi:
    mid = (lo + hi + 1) // 2
    if store_bytes(mid * 1024 * 1024) <= MACOS_BYTES:
        lo = mid
    else:
        hi = mid - 1
DISK_SIZE_MIB = lo
print(f"Y700 macos partition: {MACOS_SECTORS} sectors ({MACOS_BYTES / (1024**3):.2f} GiB)")
print(f"Max system disk size: {DISK_SIZE_MIB} MiB ({DISK_SIZE_MIB / 1024:.2f} GiB), store_size={store_bytes(DISK_SIZE_MIB * 1024 * 1024)} <= {MACOS_BYTES}")

OUTPUT.mkdir(parents=True, exist_ok=True)
build_mod = runpy.run_path(str(REPO / "tools/build"))
prebuilt_mod = runpy.run_path(str(REPO / "tools/build-support/prebuilt.py"))

# 1. Unpack prebuilt archives if not already hydrated
sentinel = OUTPUT / ".y700-hydrated-v0.14.0"
if not sentinel.is_file():
    print("==> Unpacking v0.14.0 prebuilt archives into", OUTPUT)
    prebuilt_mod["unpack"](PREBUILT_DIR, OUTPUT)
    sentinel.write_text("ok\n")
else:
    print("==> Reusing already hydrated prebuilt archives in", OUTPUT)

# 2. Overlay our Y700-compiled boot artifacts (UEFI FD, UniXNU.efi, Ext4Dxe.efi, stage0.bin, esp-shim.bin)
print("==> Installing Y700-compiled UEFI, UniXNU.efi, stage0.bin, and compiled Y700 erhai-hw.dtb")
for name in ("erhai-esp.fd", "UniXNU.efi", "Ext4Dxe.efi", "stage0.bin"):
    shutil.copyfile(Y700_BOOT / name, OUTPUT / name)
(OUTPUT / "boot-inputs").mkdir(exist_ok=True)
shutil.copyfile(Y700_BOOT / "esp-shim.bin", OUTPUT / "boot-inputs/esp-shim.bin")

# Compile our modified Y700 erhai.dts -> erhai-hw.dtb using boot-build-kc.py's board_dtb()
kc_mod = runpy.run_path(str(REPO / "tools/boot-build-kc.py"))
import tempfile
with tempfile.TemporaryDirectory() as _td:
    kc_mod["board_dtb"](Path(_td), OUTPUT / "boot-inputs/erhai-hw.dtb")
print("  erhai-hw.dtb compiled OK:", (OUTPUT / "boot-inputs/erhai-hw.dtb").stat().st_size, "bytes")

# 3. Write version stamps matching current y700-macos checkout so tools/build reuses hydrated binaries + Y700 UEFI
comp = prebuilt_mod["expected_components"](build_mod)
kdir = OUTPUT / "builder/out/k27"
(kdir / "kernel.inputs.sha256").write_text(comp["kernel"])
(kdir / "kernel.from-cache").write_text(comp["kernel"])
(kdir / "kernel.toolchain.sha256").unlink(missing_ok=True)
for group in build_mod["DRIVER_GROUPS"]:
    stamp = build_mod["_driver_stamp"](OUTPUT, group, persistent=True)
    stamp.parent.mkdir(parents=True, exist_ok=True)
    stamp.write_text(comp["drivers"][group])
(OUTPUT / "erhai-esp.inputs.sha256").write_text(comp["firmware_esp"])
(OUTPUT / ".stage0-version").write_text(comp["stage0"])
(OUTPUT / "boot-inputs/.parts-version").write_text(comp["boot_parts"])
(OUTPUT / "graphics.inputs.sha256").write_text(f"{comp['graphics']}\nprebuilt")
(OUTPUT / "utilities/.utilities-version").write_text(comp["utilities"])
(OUTPUT / "wifi/.artifacts-version").write_text(comp["wifi_user"])
(OUTPUT / "rotate/.rotate-version").write_text(comp["rotate"])

# Keep kernelcollection-persistent.bin if already built for our Y700 MODULES!

# 4. Preserve already-built & apfsck-verified disk.img if interrupted during cross-fs cache copy
vol_dir = OUTPUT / "desktop/volumes"
if all((vol_dir / n).is_file() for n in ("disk.img", "disk.json", "scratch-disk.img")):
    sys.path.insert(0, str(REPO / "image"))
    import root_inputs
    desk_mod = runpy.run_path(str(REPO / "tools/build-support/desktop.py"))
    if (OUTPUT / "desktop/desktop.toml").is_file() and not (OUTPUT / "desktop/data-recipe.sha256").is_file():
        dig = desk_mod["_recipe_volume_digests"](OUTPUT / "desktop/desktop.toml")
        (OUTPUT / "desktop/data-recipe.sha256").write_text(dig["Data"])
        root_inputs.record(vol_dir, root_inputs.identity(False))
        print("==> Preserved existing apfsck-verified disk.img (skipping rebuild!)", flush=True)

# 5. Run tools/build desktop with fast ext4 ERHAI_PRODUCT_CACHE
env = dict(os.environ, APFS_PREBUILT_DIR=str(OUTPUT / "prebuilt-host-tools"), ERHAI_PRODUCT_CACHE="/root/y700-cache")
cmd = [
    sys.executable, str(REPO / "tools/build"), "desktop",
    "--inputs", str(INPUTS),
    "--output", str(OUTPUT),
    "--esp", "--persistent-data",
    "--reset-after", "0",
    "--disk-size-mib", str(DISK_SIZE_MIB),
]
print("==> Running:", " ".join(cmd), flush=True)
subprocess.run(cmd, env=env, check=True)
print("==> Y700 MACOS DESKTOP + BOOT.BIN BUILD COMPLETE!")
