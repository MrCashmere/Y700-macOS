# SPDX-License-Identifier: LicenseRef-MITNC-1.0
"""Prepare the isolated macOS builder, including the public v0.14 board objects."""
from pathlib import Path
import hashlib
import os
import runpy
import shutil
import struct
import subprocess as sp
import sys
import tempfile
import tomllib
import zlib

from fetch import ROOT, SRC, CACHE, CONDA, KERNEL, PINS, sha, check

WORK = ROOT/"work"
I = ROOT/"peripheral-build/i"
PRIVATE = ROOT/"peripheral-build/private"
E = ROOT/"settings/candidate/E-dual-settings.BOOT.BIN"
OLD = "e1020c3106948166463738fe5f19747bd3a8144a"
TOUCH = "b938cc858f78b403bd1de1c015c6cd34acc03eb3"
V4 = "507f92f1188444fa7ebf665f427ea7dbe5fec8dff48965217500fe3c13e20956"


def run(*args, **kw):
    sp.run(args, check=True, **kw)


def script(path, body):
    path.write_text("#!/bin/bash\nset -eu\n" + body + "\n")
    path.chmod(0o700)


def toolchain():
    # GNU tar invokes xz, whereas macOS bsdtar can read XZ itself. Check the actual pinned member.
    try:
        run("tar", "-tf", CACHE/"7z.tar.xz", "7zz", stdout=sp.DEVNULL)
    except (OSError, sp.CalledProcessError) as exc:
        raise ValueError("tar must read the verified XZ archive and find 7zz") from exc
    llvm = ROOT/"llvm18"
    tools = ROOT/"bin"
    for d in (tools, llvm, I/"host-deps"):
        d.mkdir(parents=True, exist_ok=True)
    for name in CONDA:
        payload = sp.check_output(["tar", "-xOf", CACHE/name, "pkg-*.tar.zst"])
        run("tar", "-xf", "-", input=payload, cwd=llvm)
    zstd = Path(sp.check_output(["brew", "--prefix", "zstd"], text=True).strip())/"lib/libzstd.1.dylib"
    check(zstd.is_file(), "brew install zstd")
    (llvm/"lib/libzstd.1.dylib").unlink(missing_ok=True)
    (llvm/"lib/libzstd.1.dylib").symlink_to(zstd)
    run("tar", "-xf", CACHE/"7z.tar.xz", "7zz", cwd=tools)
    run("tar", "-xf", CACHE/"unicorn.whl", cwd=I/"host-deps")
    script(tools/"python3", 'exec "$Y700_HOST_PYTHON" "$@"')
    for cmd in ("clang", "clang++"):
        script(tools/cmd, '''case " $* " in
  *arm64e-apple-ios*) exec "$Y700_LLVM/bin/clang-18" -resource-dir "$Y700_LLVM/lib/clang/18" -nostdlibinc -isysroot / "$@" ;;
  *) exec /usr/bin/"${0##*/}" "$@" ;;
esac''')
    script(tools/"llvm-mc", '''[[ $1 == -triple=aarch64 && $2 == -filetype=obj ]]
shift 2
exec /usr/bin/clang -target aarch64-none-elf -c "$@"''')
    for cmd in ("nm", "objcopy"):
        script(tools/f"llvm-{cmd}", f'exec "$Y700_LLVM/bin/llvm-{cmd}-18" "$@"')
    script(tools/"llvm-objdump", '''case "$*" in
    *ErhaiButtons.o*|*AudioSequence.o*|*Sm8750Policy.o*|*Nt36536.o*|*Y700Sdhc.o*)
        exec "$Y700_LLVM/bin/llvm-objdump-18" --print-imm-hex "$@" ;;
esac
# Original board audits parse LLVM 15 decimal immediates, without 18's
# trailing alternate-value comment. Preserve every instruction and fail closed.
set -o pipefail
"$Y700_LLVM/bin/llvm-objdump-18" --no-print-imm-hex "$@" | sed -E 's/[[:space:]]+; =0x[[:xdigit:]]+$//'
''')
    run(llvm/"bin/clang-18", "--version")
    run("llvm-nm", "--version")


def environment():
    os.umask(0o077)
    check(__debug__ and sys.version_info >= (3, 11), "Python 3.11+ with assertions required")
    os.environ.update(Y700_HOST_PYTHON=sys.executable, Y700_LLVM=str(ROOT/"llvm18"),
                      Y700_UNICORN_PYTHON="/usr/bin/python3", PATH=str(ROOT/"bin")+":"+os.environ["PATH"],
                      Y700_ACF=str(ROOT/"stock.acf"), Y700_ACDB=str(ROOT/"stock.acdb"),
                      PYTHONPATH=str(I/"host-deps"), PYTHONDONTWRITEBYTECODE="1",
                      Y700_BUILD_OUT=str(I), DYLD_FALLBACK_LIBRARY_PATH="/usr/lib")
    for var in ("Y700_E_BOOT", "Y700_E_SHA256", "Y700_E_DUAL", "Y700_G3_G5",
                "Y700_I3_BUILD", "Y700_I3_SHA256", "PYTHONOPTIMIZE"):
        os.environ.pop(var, None)


def kernel():
    src = (CACHE/"kernel.zip.part").read_bytes()
    start = 30 + sum(struct.unpack_from("<HH", src, 26))
    data = zlib.decompress(src[start:start+KERNEL["compressed"]], -15)
    check(hashlib.sha256(data).hexdigest() == KERNEL["sha256"], "Apple kernelcache")
    func = runpy.run_path(str(SRC/"y700-macos/tools/build-support/decompress-kernelcache.py"))["im4p_payload"]
    dest = WORK/"driver-inputs/desktop_collection.bin"
    dest.parent.mkdir(parents=True, exist_ok=True)
    raw = sp.check_output(["compression_tool", "-decode", "-a", "lzfse"], input=func(data))
    if raw.startswith(bytes.fromhex("cafebabe")):
        n = int.from_bytes(raw[4:8], "big")
        entries = struct.iter_unpack(">5I", raw[8:8+20*n])
        raw, = [raw[o:o+size] for cpu, _, o, size, _ in entries if cpu == 0x100000c]
    pin = tomllib.loads((PINS/"kernel-build.lock.toml").read_text())["desktop_collection"]
    check(hashlib.sha256(raw).hexdigest() == pin["sha256"], "desktop collection")
    dest.write_bytes(raw)


def objects():
    # Use only git objects and a temporary historical tree. Never edit a checkout.
    with tempfile.TemporaryDirectory(dir=ROOT) as folder:
        stage = Path(folder)
        for rev, name in [(OLD, "original"), (TOUCH, "touch")]:
            d = stage/name
            d.mkdir()
            run("tar", "-xf", "-", cwd=d, input=sp.check_output(["git", "-C", SRC, "archive", rev]))
        src = stage/"original"
        run(sys.executable, "-B", src/"prepare_vendor.py", ROOT/"upstream-014")
        run("tar", "-xf", CACHE/"v014.tar.zst", cwd=stage)
        for d in ("builder", "persistent-kexts", "native-kexts"):
            shutil.copytree(stage/d, WORK/d)
        overlay = src/"y700_dual/overlay.py"
        overlay.write_text(overlay.read_text().replace("Path('/root/y700-build/native-kexts')",
                                                      "(HERE.parents[1]/'native-kexts')"))
        run(sys.executable, "-B", Path(__file__), "--compile", stage)
    print("PASS public driver objects")


def compile_stage(stage):
    src = stage/"original"
    sys.path.insert(0, str(src/"y700_input"))
    import build_input
    import overlay
    d, a = build_input.display, build_input.av
    d.work = a.W = overlay.WORK = WORK
    d.k = a.K = overlay.KEXT = WORK/"native-kexts"
    overlay.POWER = d.k/"ErhaiPower"
    d.d = d.k/"Sm8750Dpu"
    for function in (overlay.prepare, overlay.host, overlay.power, a.lamps, d.specialize):
        function()
    a.audio(False)
    sys.path.insert(0, str(SRC))
    from y700_turnipmetal import board_firmware
    board_firmware.check_profile()
    for member, pin, dest in [
        (board_firmware.TOUCH, board_firmware.touch_pin(), "touch_fw/novatek_ts_csot_3k_fw.bin"),
        (board_firmware.ADRENO+"/"+board_firmware.ZAP, board_firmware.GPU_PINS[board_firmware.ZAP],
         "gpu_fw/"+board_firmware.ZAP),
    ]:
        fw = sp.check_output(["7zz", "x", "-so", ROOT/"project.img", "Library/Firmware/"+member])
        board_firmware.check_image(member, fw, pin)
        if member == board_firmware.TOUCH:
            check(not any(fw[-4096:]), "touch padding")
            fw = fw[:-4096]
        path = src/"backups"/dest
        path.parent.mkdir(parents=True)
        path.write_bytes(fw)
    for name in ("patch_y700_touch.py", "patch_y700_gpu_bt.py"):
        path = src/name
        path.write_text(path.read_text().replace('Path("/root/y700-build")', 'Path('+repr(str(WORK))+')'))
        run(sys.executable, "-B", path)
    touch = stage/"touch"
    sys.path.insert(0, str(touch/"y700_native"))
    import build_native
    build_native.overlay(["-DY700_BUILTIN", "-I", touch/"y700_builtin", "-I", touch/"y700_native"])


def project(inputs):
    boot = inputs/"BOOT.BIN"
    check(sha(boot) == V4, "expected original v4 BOOT.BIN, see README")
    sys.path.insert(0, str(SRC/"y700-macos/image"))
    import packed_ramdisk
    import trust_gate
    _, _, rd, _ = trust_gate.payload(boot)
    size, extents = packed_ramdisk.regions(packed_ramdisk.split(rd)[1])
    check(size == 106954752, "Project geometry")
    with (ROOT/"project.img").open("wb") as f:
        f.truncate(size)
        for off, data in extents:
            f.seek(off)
            f.write(data)
    for name in ("stock.acdb", "stock.acf"):
        shutil.copyfile(inputs/name, ROOT/name)


if __name__ == "__main__":
    check(sys.argv[1] == "--compile", "internal command")
    compile_stage(Path(sys.argv[2]))
