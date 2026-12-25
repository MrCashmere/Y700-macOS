# SPDX-License-Identifier: LicenseRef-MITNC-1.0
"""Audit or archive complete stock-to-macOS installation inputs. Never opens a device."""
import argparse
import hashlib
import json
import os
from pathlib import Path
import runpy
import struct
import subprocess
import sys
import tempfile
import zipfile

from fetch import SRC, check, sha
from factory import FACTORY_SHA
from storage import (RAM, MODELS, PAGES, BLOCK, LOGICAL, MAP, BLANK, LAYOUT, checked,
                     regular, disk, stock, capacity, matrix, seed, system_disk)

TOOLS = SRC/"y700-macos/tools"
TM = SRC.parent/"turnip-build/TB322FC-TurnipMetal-02"
PROGRAMMER = "xbl_s_devprg_ns.melf"
PROGRAMMER_SHA = "8cc88ed5aab39bd7301205eeef07692625e9d8a72f449c43b477885861e968d6"


def board(folder, ram):
    # A live FDT is used for DDR checks only. Never place it in the archive.
    memory = runpy.run_path(str(TOOLS/"erhai-memory.py"))
    path = folder/"live.dtb"
    check(path.is_file() and not path.is_symlink() and 40 <= path.stat().st_size <= 8*2**20,
          f"{ram} GB live.dtb missing or invalid")
    banks = memory["extract"](path)["banks"]
    check(sum(b-a for a, b in banks) == ram*2**30, "DDR size differs from profile")
    image = regular(folder/"boot.img", 96*2**20)
    boot = image.read_bytes()
    tools = runpy.run_path(str(TOOLS/"boot-hook.py"))
    info = tools["inspect_hooked_boot"](boot)
    check(info and not info["have_android"], "expected standalone boot image")
    valid, error = tools["matches_stage0_and_uefi"](
        boot, stage0_path=folder/"stage0.bin", uefi_path=folder/"uefi-esp.img")
    check(valid, error)
    efi = folder/"UniXNU.efi"
    check(efi.is_file() and not efi.is_symlink() and 256 <= efi.stat().st_size <= 32*2**20,
          "missing UniXNU.efi")
    data = efi.read_bytes()
    pe = struct.unpack_from("<I", data, 60)[0]
    check(data[:2] == b"MZ" and data[pe:pe+6] == b"PE\0\0\x64\xaa"
          and data[pe+24:pe+26] == b"\x0b\x02" and data[pe+92:pe+94] == b"\x0a\0",
          "expected AArch64 EFI application")
    return image, efi


def candidate():
    darwin = TM/"EFI/DARWIN"
    boot = darwin/"BOOT.BIN"
    sensors = darwin/"erhai-sensors.pack"
    check(boot.is_file() and not boot.is_symlink() and sensors.is_file()
          and not sensors.is_symlink() and sha(sensors) == FACTORY_SHA, "expected factory candidate")
    boot_sha = sha(boot)
    check((TM/"SHA256SUMS").read_text() == f"{boot_sha}  EFI/DARWIN/BOOT.BIN\n"
          f"{FACTORY_SHA}  EFI/DARWIN/erhai-sensors.pack\n", "candidate digests")
    seed(boot)
    return {f"shared/EFI/DARWIN/{file.name}": (file, digest)
            for file, digest in [(boot, boot_sha), (sensors, FACTORY_SHA)]}


def inventory(args):
    samples, files, missing = {}, {}, []
    for folder in args.gpt:
        total = stock(folder, 0)
        stock(folder, 4)
        gb = capacity(total)
        check(gb not in samples, "duplicate stock capacity")
        samples[gb] = total
    for row in matrix(samples):
        print(f"{row['ram_gb']:2}/{row['storage_gb']:4} GB   {row['geometry']:10}   "
              f"remaining {row['unassigned_userdata_blocks']*BLOCK/2**30:.2f} GiB   hardware untested")
    if args.stage == "matrix":
        return
    for gb in sorted(MODELS.keys()-samples.keys()):
        missing.append(f"{gb} GB stock GPT pair for LUN0 and LUN4")
    for ram in RAM:
        folder = args.board/str(ram) if args.board else None
        if not folder or not folder.is_dir():
            missing.append(f"{ram} GB TB322FC standalone boot profile and live FDT")
            continue
        boot, efi = board(folder, ram)
        files[f"{ram}/boot.img"] = (boot, sha(boot))
        files[f"{ram}/EFI/UniXNU/UniXNU.efi"] = (efi, sha(efi))
        print("PASS standalone Stage 0, UEFI, DDR and EFI structure", ram)
    if args.stock:
        prog = checked(args.stock/PROGRAMMER, 1697740, PROGRAMMER_SHA)
        files["stock/"+PROGRAMMER] = (prog, PROGRAMMER_SHA)
        print("PASS stock programmer file digest only")
    else:
        missing.append("stock programmer")
    if TM.is_dir():
        files.update(candidate())
        print("PASS candidate digests, factory defaults and empty seed", LOGICAL)
    else:
        missing.append("TurnipMetal 02 candidate")
    if args.disk:
        meta = disk(args.disk)
        for name, digest in [("layout.json", LAYOUT), ("pages.bin", MAP), ("macos_nvram.bin", BLANK)]:
            files["system/"+name] = (args.disk/name, digest)
        for _, _, name, digest in meta["segments"]:
            files["system/"+name] = (args.disk/name, digest)
        print("PASS system disk", len(meta["segments"]), "segments,", meta["present"], "present pages")
    else:
        missing.append("self-contained system disk")
    if missing:
        for reason in missing:
            print("MISSING", reason, flush=True)
        raise SystemExit(2)
    # The archive includes no target GPT, serials or calibration. An authorized
    # installer must recheck the actual device and create its own identity on site.
    manifest = dict(model="TB322FC", requires_unlocked_bl=True, device_writes=False,
                    kind="stock-install-inputs", sector_bytes=BLOCK, matrix=matrix(samples),
                    system_logical_bytes=LOGICAL, directly_flashable=False)
    if args.stage == "pack":
        subprocess.run([sys.executable, "-B", SRC/"y700_build/pipeline.py", "verify", "--offline"],
                       check=True)
        with tempfile.TemporaryDirectory() as tmp:
            header = Path(tmp)/"header.bin"
            header.write_bytes(system_disk.store_header(PAGES, meta["present"]))
            files["system/header.bin"] = (header, sha(header))
            archive(args.output, manifest, files)
    else:
        print("PASS offline input checks only")


def archive(dest, manifest, files):
    dest = dest.absolute()
    check(not dest.exists() and not dest.is_symlink() and not dest.resolve().is_relative_to(SRC),
          "choose a new file outside the checkout")
    record = json.dumps(dict(manifest, sha256={k: h for k, (_, h) in files.items()}),
                        sort_keys=True, indent=2).encode()+b"\n"
    with tempfile.TemporaryDirectory(dir=dest.parent) as tmp:
        path = Path(tmp)/"local.zip"
        with zipfile.ZipFile(path, "x", allowZip64=True) as z:
            z.writestr("manifest.json", record)
            for name, (source, _) in sorted(files.items()):
                check(source.is_file() and not source.is_symlink(), "unexpected archive input")
                z.write(source, name)
        with zipfile.ZipFile(path) as z:
            check(z.read("manifest.json") == record, "archive manifest")
            for name, (_, digest) in files.items():
                with z.open(name) as f:
                    check(hashlib.file_digest(f, "sha256").hexdigest() == digest, "archive readback: "+name)
        os.link(path, dest)
    print("PASS local source archive, not a flashable image:", dest.name)


def main():
    os.umask(0o077)
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("stage", choices=("matrix", "audit", "pack"))
    parser.add_argument("--gpt", type=Path, action="append", default=[], help="one stock GPT directory per capacity")
    parser.add_argument("--board", type=Path, help="directory with 12/ and 16/ profiles")
    parser.add_argument("--disk", type=Path, help="system layout, bitmap, blank NVRAM and all segments")
    parser.add_argument("--stock", type=Path, help="matching factory images directory")
    parser.add_argument("--output", type=Path)
    args = parser.parse_args()
    if (args.stage == "pack") != bool(args.output):
        parser.error("--output is required exclusively for pack")
    if args.stage == "matrix" and any((args.board, args.disk, args.stock)):
        parser.error("matrix supports only --gpt")
    check(__debug__, "assertions must be enabled")
    inventory(args)


if __name__ == "__main__":
    main()
