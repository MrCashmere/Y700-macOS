# SPDX-License-Identifier: LicenseRef-MITNC-1.0
"""One clean checkout of the FC source in an isolated directory. No hardware access."""
import argparse
import os
from pathlib import Path
import platform
import shutil
import sys
import tempfile

from bootstrap import (ROOT, SRC, CACHE, I, PRIVATE, WORK, E, V4, check, sha,
                       environment, kernel, objects, project, run, toolchain)
from fetch import fetch, archive_tool
import factory

HERE = Path(__file__).resolve().parent
TM = ROOT/"turnip-build/TB322FC-TurnipMetal-03"
ASSETS = {
    "BOOT.BIN": V4,
    "vendor_boot.img": "6d976a9c766848eaaedd24ccb068b0ac7e413da8290515fa55e34ff743c1933c",
    "dtbo.img": "4a5dd329a4ae635726d261dff0ad66e3f62506365a6bfe47a282d79d5bb90c1e",
    "stock.acdb": "9d4b5fd0f21bb2fe1fd91fddeb97fe5f5acd3a9ccd0b8251c01103d47a879c47",
    "stock.acf": "9f2a14b4148c7dc4bc54f3a38d859a4939101e0e32387a626d62237b88074bb4",
}


def py(script, *args):
    run(sys.executable, "-B", "-u", SRC/script, *args, cwd=SRC)


def validate(inputs):
    failures = []
    for name, expected in ASSETS.items():
        f = inputs/name
        if not f.is_file() or f.is_symlink() or sha(f) != expected:
            failures.append(name)
    check(not failures, "missing or unexpected local inputs: "+", ".join(failures))
    with tempfile.TemporaryDirectory() as d:
        factory.write(inputs/"vendor", Path(d))
    print("PASS local inputs")


def import_files(source, offline):
    target = ROOT/"inputs"
    check(not target.exists() and not target.is_symlink(), "inputs already exists")
    with tempfile.TemporaryDirectory(dir=ROOT) as temp:
        if platform.system() == "Darwin":
            archive_tool(offline)
            run("tar", "-xf", CACHE/"7z.tar.xz", "7zz", cwd=temp)
            extractor = Path(temp)/"7zz"
        else:
            extractor = "7zz"
        staged = Path(temp)/"inputs"
        staged.mkdir()
        if (source/"BOOT.BIN").is_file():
            shutil.copyfile(source/"BOOT.BIN", staged/"BOOT.BIN")
        else:
            # Import just the original Darwin file, never a device identity or Android loader.
            with (staged/"BOOT.BIN").open("xb") as f:
                run(extractor, "x", "-so", source/"esp.template.fat", "EFI/DARWIN/BOOT.BIN", stdout=f)
        for name in ("vendor_boot.img", "dtbo.img"):
            shutil.copyfile(source/name, staged/name)
        vendor = staged/"vendor"
        vendor.mkdir()
        image = source/"vendor.img"
        if not image.exists():
            image = source/"super_7.img"
        run(extractor, "x", "-y", image, "etc/sensors/config", "etc/sensors/sns_reg_config",
            "firmware/haptic_ram.bin", "firmware/aw882xx_acf.bin",
            "etc/acdbdata/sun_qrd_sku2/QRD_sun_sku2_acdb_cal.acdb", cwd=vendor)
        (vendor/"firmware/aw882xx_acf.bin").rename(staged/"stock.acf")
        (vendor/"etc/acdbdata/sun_qrd_sku2/QRD_sun_sku2_acdb_cal.acdb").rename(staged/"stock.acdb")
        validate(staged)
        staged.rename(target)


def board(inputs):
    check(not WORK.exists() and not E.exists(), "use a fresh workspace for E")
    validate(inputs)
    kernel()
    project(inputs)
    objects()
    py("y700_build/reference.py", inputs/"BOOT.BIN")


def combined(inputs):
    validate(inputs)
    check(E.is_file() and sha(E) == (PRIVATE/"E.sha256").read_text().strip(), "E missing or inconsistent")
    check(not (I/"camera").exists(), "camera staging directory already exists")
    factory.write(inputs/"vendor", PRIVATE)
    link = I/"private"
    if link.is_symlink():
        check(link.resolve() == PRIVATE, "wrong private inputs")
    else:
        link.symlink_to("../private", target_is_directory=True)
    py("y700_usb3/stock_phy.py", "--stock", inputs)
    py("y700_refresh/test_f11.py", "--objects")
    py("y700_refresh/test_cursor_probe.py")
    run("bash", "y700_perf/build.sh")
    run("bash", "y700_camera/build.sh", I/"camera")
    py("y700_camera/audit.py", I/"camera")
    py("y700_peripherals/desktop.py", I/"apps")
    py("y700_peripherals/desktop.py", I/"apps-exp", "--experimental")
    py("y700_peripherals/project.py", I/"upstream", I/"apps")
    py("y700_peripherals/project.py", I/"combined", I/"apps-exp", I/"camera/install")
    for kind in ("upstream", "combined"):
        py("y700_peripherals/build.py", kind)
    record()
    run("bash", "y700_peripherals/test.sh", PRIVATE/"erhai-sensors.pack")
    print("PASS I desktop, upstream control, combined bundle and factory sensor loader")


def record():
    sys.path.insert(0, str(SRC/"y700_turnipmetal"))
    import lab
    import receipt
    receipt.record(I, lab.BASE_KC)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("stage", choices=["fetch", "import", "check", "host", "e", "i", "tm", "verify", "all"])
    parser.add_argument("--source", type=Path, help="external v4 and stock input directory")
    parser.add_argument("--offline", action="store_true", help="only use verified downloads already on disk")
    args = parser.parse_args()
    if args.source:
        args.source = args.source.resolve()
    os.chdir(SRC)
    os.umask(0o077)
    check(__debug__, "remove -O and PYTHONOPTIMIZE")
    stage = args.stage
    inputs = ROOT/"inputs"
    if stage == "check":
        return validate(inputs)
    if stage == "import":
        if not args.source:
            parser.error("import requires --source")
        return import_files(args.source, args.offline)
    if stage == "fetch":
        import board_source
        board_source.prepare(args.offline)
        fetch(args.offline)
        import metal_source
        return metal_source.prepare(args.offline)
    if stage == "host":
        run("bash", "check.sh")
        py("y700_turnipmetal/lab.py", "--tm03", "--host-only")
        return
    check(platform.system() == "Darwin" and platform.machine() == "arm64",
          "image builds need Apple Silicon macOS, see README")
    # The I setup changes PYTHONPATH to its Unicorn dependencies. The
    # separate native compiler process needs the caller's Mesa tools.
    compiler_env = os.environ.copy() if stage in ("tm", "all") else None
    environment()
    fetch(args.offline)
    if compiler_env is not None:
        import metal_source
        metal_source.prepare(args.offline)
        metal_source.bundle.cached(env=compiler_env)
    if stage == "all":
        run("bash", "check.sh")
    if stage in ("e", "all"):
        check(not any((ROOT/p).exists() for p in ("work", "settings", "project.img", "peripheral-build", "bin", "llvm18", "stock.acdb", "stock.acf")),
              "existing build output, choose a fresh workspace")
        validate(inputs)
        toolchain()
        board(inputs)
    if stage in ("i", "all"):
        combined(inputs)
    if stage in ("tm", "all"):
        py("y700_turnipmetal/lab.py", "--tm03", "--rebuilt-i", "--boot", TM)
    if stage in ("tm", "verify", "all"):
        py("y700_turnipmetal/lab.py", "--tm03", "--rebuilt-i", "--verify", TM)


if __name__ == "__main__":
    main()
