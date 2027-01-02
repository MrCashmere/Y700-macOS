#!/usr/bin/env python3
# SPDX-License-Identifier: LicenseRef-MITNC-1.1
# Rights-Reserved: TDM reserved under EU 2019/790 Art. 4(3), subject to LICENSE
"""Offline host tests for UniToolKit. No device, network, root or 7-Zip required."""
from __future__ import annotations

from contextlib import redirect_stderr, redirect_stdout
import hashlib
import importlib.util
import io
import json
import os
from pathlib import Path
import plistlib
import posixpath
import re
import shutil
import stat
import struct
import subprocess
import sys
import tempfile
import unittest
import zipfile
from unittest import mock

HERE = Path(__file__).resolve().parent
REPO = HERE.parent
sys.path.insert(0, str(HERE))

from unitoolkit import DEFAULT_PACKAGE_VERSION, PROJECT_SOURCE_VERSION, __version__  # noqa: E402
from unitoolkit import cli, devices, edl, packaging, release, sensorpack, sensors  # noqa: E402

BLOCK = 4096
INODE_SIZE = 256


def sha256(data: bytes) -> str:
    return hashlib.sha256(data).hexdigest()


def write_tool(directory: Path, name: str, source: str) -> Path:
    if os.name == "nt":
        script = directory / (name + ".py")
        script.write_text(source)
        wrapper = directory / (name + ".cmd")
        wrapper.write_text(f'@echo off\r\n"{sys.executable}" "{script}" %*\r\n')
        return wrapper
    path = directory / name
    path.write_text(f"#!{sys.executable}\n" + source)
    path.chmod(0o755)
    return path


def checksum_check() -> list[str] | None:
    shasum = shutil.which("shasum")
    if shasum:
        return [shasum, "-a", "256", "-c", "SHA256SUMS"]
    sha256sum = shutil.which("sha256sum")
    if sha256sum:
        return [sha256sum, "-c", "SHA256SUMS"]
    return None


def dir_block(entries: list[tuple[int, int, str]]) -> bytes:
    data = bytearray()
    for inode, kind, name in entries:
        raw = name.encode()
        width = (8 + len(raw) + 3) & ~3
        entry = struct.pack("<IHBB", inode, width, len(raw), kind) + raw
        entry += b"\0" * (width - len(entry))
        data += entry
    return bytes(data)


def inode_bytes(mode: int, size: int, block: int) -> bytes:
    node = bytearray(INODE_SIZE)
    struct.pack_into("<H", node, 0, mode)
    struct.pack_into("<I", node, 4, size)
    struct.pack_into("<I", node, 32, 0x80000)
    struct.pack_into("<HHI", node, 40, 0xF30A, 1, 4)
    struct.pack_into("<IHHI", node, 52, 0, 1, 0, block)
    return bytes(node)


def make_ext4_persist(registry: dict[str, bytes], metadata: dict[str, bytes] | None = None) -> bytes:
    """Build a minimal 4 KiB-block ext4 image accepted by the persist reader."""
    meta = {"sns_reg_version": b"version=1", "parsed_file_list.csv": b"a\nb\n"}
    if metadata:
        meta.update(metadata)
    inode_count = 5 + len(meta) + len(registry)
    nodes: dict[int, tuple[str, bytes]] = {}
    registry_inodes = []
    next_inode = 6
    for name, body in sorted(meta.items()):
        registry_inodes.append((next_inode, 1, name))
        nodes[next_inode] = ("file", body)
        next_inode += 1
    inner = []
    for name, body in sorted(registry.items()):
        inner.append((next_inode, 1, name))
        nodes[next_inode] = ("file", body)
        next_inode += 1
    nodes[5] = ("dir", dir_block(inner))
    nodes[4] = ("dir", dir_block([(5, 2, "registry")] + registry_inodes))
    nodes[3] = ("dir", dir_block([(4, 2, "registry")]))
    nodes[2] = ("dir", dir_block([(3, 2, "sensors")]))
    inode_table_blocks = (inode_count * INODE_SIZE + BLOCK - 1) // BLOCK
    data_start = 4 + inode_table_blocks
    data_blocks: list[bytes] = []
    inode_blocks: dict[int, int] = {}
    for number in range(2, inode_count + 1):
        kind, payload = nodes[number]
        block = data_start + len(data_blocks)
        inode_blocks[number] = block
        padded = payload + b"\0" * (-len(payload) % BLOCK)
        data_blocks.append(padded)
    total_blocks = data_start + len(data_blocks)
    image = bytearray(total_blocks * BLOCK)
    superblock = memoryview(image)[1024:2048]
    struct.pack_into("<I", superblock, 0, inode_count)
    struct.pack_into("<I", superblock, 4, total_blocks)
    struct.pack_into("<I", superblock, 20, 0)
    struct.pack_into("<I", superblock, 24, 2)  # 1024 << 2 = 4096
    struct.pack_into("<I", superblock, 32, total_blocks)
    struct.pack_into("<I", superblock, 40, inode_count)
    struct.pack_into("<H", superblock, 56, 0xEF53)
    struct.pack_into("<H", superblock, 88, INODE_SIZE)
    struct.pack_into("<H", superblock, 254, 32)
    struct.pack_into("<I", image, BLOCK + 8, 4)  # inode table block
    for number in range(2, inode_count + 1):
        kind, payload = nodes[number]
        mode = 0o040755 if kind == "dir" else 0o100644
        offset = 4 * BLOCK + (number - 1) * INODE_SIZE
        image[offset:offset + INODE_SIZE] = inode_bytes(mode, len(payload), inode_blocks[number])
    for index, block in enumerate(data_blocks):
        offset = (data_start + index) * BLOCK
        image[offset:offset + len(block)] = block
    return bytes(image)


def sensor_fixtures():
    vendor = {
        "sns_reg_config": b'{"config": {}}',
        "config/json.lst": b"pakala_lsm6dso_0.json\n",
        "config/pakala_lsm6dso_0.json": b'{"pakala_lsm6dso_0": {}}',
    }
    registry = {
        "sns_reg_version": b"version=1",
        "parsed_file_list.csv": b"a\nb\n",
    }
    for index in range(60):
        registry[f"registry/group_{index:02}.json"] = f'{{"group": {index}}}'.encode()
    soc0 = dict(sensorpack.TB322FC_SOC)
    return vendor, registry, soc0


def make_boot_bin(kernel: bytes = b"K" * 64, tree: bytes = b"T" * 48,
                  ramdisk: bytes = b"R" * 32, trust: bytes = b"C" * 16) -> bytes:
    header = struct.pack("<4I", len(kernel), len(tree), len(ramdisk), len(trust))
    return header + b"\0" * 1024 + kernel + tree + ramdisk + trust


def candidate_boot(version="0.15.0", *, revision="local-source", driver=None, copies=1):
    # Synthetic framing from y700_peripherals/test_release.py, no firmware input.
    value = f"Y700-macOS TB322FC I v{version} ({revision})\0".encode()
    record = b"system-firmware-version".ljust(32, b"\0") + struct.pack("<I", len(value)) + value
    rows = [dict(CFBundleIdentifier=f"org.erhai.driver.Test{i}", CFBundleVersion=version,
                 CFBundleShortVersionString=version) for i in range(30)]
    if driver is not None:
        rows[-1]["CFBundleVersion"] = driver
    return make_boot_bin(plistlib.dumps({"_PrelinkInfoDictionary": rows}), record * copies)


def make_gpt_head(persist_first: int, persist_count: int) -> bytes:
    head = bytearray(6 * BLOCK)
    header = memoryview(head)[BLOCK:2 * BLOCK]
    header[0:8] = b"EFI PART"
    struct.pack_into("<Q", header, 72, 2)
    struct.pack_into("<I", header, 80, 4)
    struct.pack_into("<I", header, 84, 128)
    entries = memoryview(head)[2 * BLOCK:6 * BLOCK]
    entries[0:16] = b"\x01" * 16
    struct.pack_into("<QQ", entries, 0 + 32, 10, 19)
    entries[0 + 56:0 + 56 + len("boot_a") * 2] = "boot_a".encode("utf-16-le")
    entries[128:144] = b"\x02" * 16
    struct.pack_into("<QQ", entries, 128 + 32, persist_first, persist_first + persist_count - 1)
    entries[128 + 56:128 + 56 + len("persist") * 2] = "persist".encode("utf-16-le")
    return bytes(head)


FAKE_ADB = r'''
import json, os, shlex, sys
cfg = json.load(open(os.environ["FAKE_ADB_CONFIG"]))
argv = sys.argv[1:]
def emit(text):
    sys.stdout.write(text)
def fail(message):
    sys.stderr.write(message + "\n")
    sys.exit(1)
if argv[:1] == ["devices"]:
    emit(cfg.get("devices", ""))
    sys.exit(0)
if argv[:1] == ["-s"]:
    serial = argv[1]
    argv = argv[2:]
else:
    serial = None
if serial not in cfg.get("serials", []):
    fail("error: device '%s' not found" % serial)
if len(argv) < 2 or argv[0] not in ("shell", "exec-out"):
    fail("unsupported adb invocation: %r" % (argv,))
stream, command = argv[0], argv[1]
rooted = False
if command.startswith("su -c "):
    if not cfg.get("su", True):
        fail("su: not found")
    inner = shlex.split(command[len("su -c "):])
    if len(inner) != 1:
        fail("bad su invocation")
    command = inner[0]
    rooted = True
elif command.startswith("su 0 sh -c "):
    if not cfg.get("su", True):
        fail("su: not found")
    inner = shlex.split(command[len("su 0 sh -c "):])
    if len(inner) != 1:
        fail("bad su invocation")
    command = inner[0]
    rooted = True
parts = shlex.split(command)
if parts[:2] == ["id", "-u"]:
    emit(("0" if rooted else cfg.get("uid", "0")) + "\n")
elif parts[:1] == ["getprop"] and len(parts) == 2:
    emit(cfg.get("props", {}).get(parts[1], "") + "\n")
elif parts[:1] == ["find"] and len(parts) == 3 and parts[2] == "-type":
    fail("missing find predicate")
elif parts[:1] == ["find"] and len(parts) == 4 and parts[2:] == ["-type", "f"]:
    root = cfg["root"] + parts[1]
    if not os.path.isdir(root):
        fail("find: %s: No such file or directory" % parts[1])
    found = []
    for base, _, names in os.walk(root):
        for name in names:
            path = os.path.join(base, name)
            found.append("/" + os.path.relpath(path, cfg["root"]).replace(os.sep, "/"))
    emit("\n".join(sorted(found)) + ("\n" if found else ""))
elif parts[:1] == ["cat"] and len(parts) == 2:
    path = cfg["root"] + parts[1]
    if not os.path.isfile(path):
        fail("cat: %s: No such file or directory" % parts[1])
    data = open(path, "rb").read()
    if stream == "exec-out":
        sys.stdout.buffer.write(data)
    else:
        emit(data.decode())
else:
    fail("unsupported command: " + command)
'''


FAKE_FASTBOOT = r'''
import json, os, sys
cfg = json.load(open(os.environ["FAKE_FASTBOOT_CONFIG"]))
argv = sys.argv[1:]
if argv[:1] == ["devices"]:
    if os.path.exists(cfg["edl_marker"]):
        sys.exit(0)
    sys.stdout.write(cfg.get("devices", ""))
    sys.exit(0)
serial = None
if argv[:1] == ["-s"]:
    serial = argv[1]
    argv = argv[2:]
if argv == ["oem", "edl"] and serial in cfg.get("serials", []):
    open(cfg["edl_marker"], "w").write(serial or "")
    print("OKAY [  0.001s]")
    sys.exit(0)
sys.stderr.write("FAILED (remote: 'unknown command')")
sys.exit(1)
'''


FAKE_QDL = r'''
import json, os, shutil, sys
cfg = json.load(open(os.environ["FAKE_QDL_CONFIG"]))
argv = sys.argv[1:]
with open(cfg["log"], "a") as handle:
    handle.write(json.dumps(argv) + "\n")
if argv[:1] == ["reset"]:
    print("reset")
    sys.exit(0)
if "read" in argv:
    index = argv.index("read")
    address, destination = argv[index + 1], argv[index + 2]
    if address == cfg["gpt_address"]:
        shutil.copyfile(cfg["gpt_file"], destination)
        sys.exit(0)
    if address == cfg["persist_address"]:
        shutil.copyfile(cfg["persist_file"], destination)
        sys.exit(0)
    sys.stderr.write("unexpected read address: " + address)
    sys.exit(1)
sys.stderr.write("unexpected qdl invocation: " + " ".join(argv))
sys.exit(1)
'''


def ssc_fixture(names, entries, body=b""):
    """An independent SSCPACK1 table. None means the first byte of file data."""
    start = 32 + 24 * len(entries) + len(names)
    table = b"".join(struct.pack("<QQII", start if at is None else at, size, pos, flags)
                     for at, size, pos, flags in entries) + names
    return struct.pack("<8sIIQII", b"SSCPACK1", len(entries), len(names), start + len(body),
                       sum(table) & 0xffffffff, 0) + table + body


def invalid_ssc_tables():
    # Keep the checksum and total valid so these exercise sl_check/ssp_open's own gates.
    names = b"/\0/a\0/b\0"
    root, a, b = (0, 0, 0, 1), (None, 1, 2, 0), (None, 1, 5, 0)
    yield "empty table", ssc_fixture(b"/\0", [])
    yield "empty names", ssc_fixture(b"", [root])
    yield "unterminated tail", ssc_fixture(names + b"x", [root, a], b"x")
    yield "relative", ssc_fixture(b"/\0aa\0", [root, a], b"x")
    yield "duplicate files", ssc_fixture(b"/\0/a\0/a\0", [root, a, b], b"x")
    yield "duplicate directory", ssc_fixture(names, [root, root])
    yield "file and directory", ssc_fixture(names, [root, (0, 0, 2, 1), a], b"x")
    yield "reverse order", ssc_fixture(names, [root, b, a], b"x")
    yield "misordered directory", ssc_fixture(names, [a, root], b"x")
    for label, row in (("unknown flags", (0, 0, 2, 2)), ("directory offset", (1, 0, 2, 1)),
                       ("directory size", (0, 1, 2, 1)), ("name outside table", (0, 0, len(names), 1)),
                       ("offset into table", (32, 1, 2, 0)), ("file past end", (None, 2, 2, 0)),
                       ("oversize offset", (2**64 - 1, 1, 2, 0))):
        yield label, ssc_fixture(names, [root, row], b"x")


class SensorPackTests(unittest.TestCase):
    def test_ssc_loader_size_includes_header_table_and_names(self):
        size = (4 << 20) - (32 + 2 * 24 + len(b"/\0/a\0"))
        for n in (size, size + 1):
            files = {"/a": bytes(n)}
            raw = ssc_fixture(b"/\0/a\0", [(0, 0, 0, 1), (None, n, 2, 0)], files["/a"])
            if n == size:
                self.assertEqual(len(raw), 4 << 20)
                self.assertEqual(sensorpack.pack(files), raw)
                self.assertEqual(sensorpack.unpack(raw), files)
            else:
                with self.subTest("read"), self.assertRaises(sensorpack.SensorPackError):
                    sensorpack.unpack(raw)
                with self.subTest("write"), self.assertRaises(sensorpack.SensorPackError):
                    sensorpack.pack(files)

    def test_ssc_table_matches_loader(self):
        files = {"/é": b"utf8", "/z": b"", "/a/b": b"x"}
        self.assertEqual(list(sensorpack.unpack(sensorpack.pack(files))), ["/a/b", "/z", "/é"])
        for reason, raw in invalid_ssc_tables():
            with self.subTest(reason=reason), self.assertRaises(sensorpack.SensorPackError):
                sensorpack.unpack(raw)
        # Keep the toolkit's existing UTF-8 check in addition to the loader's byte checks.
        with self.assertRaises(sensorpack.SensorPackError):
            sensorpack.unpack(ssc_fixture(b"/\xff\0", [(None, 0, 0, 0)]))

    def test_ssc_input_paths_are_unambiguous(self):
        for path in ("/a\0b", "/a/../b", "/a/./b", "/a//b", "/a/", "relative", "//double", "/"):
            with self.assertRaises(sensorpack.SensorPackError, msg=repr(path)):
                sensorpack.pack({path: b"x"})
        with self.assertRaises(sensorpack.SensorPackError):
            sensorpack.pack({"/a": b"x", "/a/b": b"y"})
        vendor, registry, soc0 = sensor_fixtures()
        with self.assertRaises(sensorpack.SensorPackError):
            sensorpack.build_pack({**vendor, "/sns_reg_config": b"other"}, registry, soc0)

    def test_roundtrip(self):
        vendor, registry, soc0 = sensor_fixtures()
        blob = sensorpack.build_pack(vendor, registry, soc0)
        files = sensorpack.unpack(blob)
        self.assertEqual(files["/vendor/etc/sensors/sns_reg_config"], vendor["sns_reg_config"])
        self.assertEqual(
            files["/mnt/vendor/persist/sensors/registry/registry/group_00.json"],
            b'{"group": 0}',
        )
        self.assertEqual(files["/sys/devices/soc0/soc_id"], b"618\n")
        self.assertNotIn("/vendor/etc/sensors", files)
        self.assertEqual(sensorpack.build_pack(vendor, registry, soc0), blob)

    def test_reference_generator_matches(self):
        source = REPO / "y700-macos/drivers/soc/sensors/make-erhai-sensor-pack.py"
        if not source.is_file():
            self.skipTest("repository checkout without the reference generator")
        spec = importlib.util.spec_from_file_location("reference_pack", source)
        reference = importlib.util.module_from_spec(spec)
        spec.loader.exec_module(reference)
        vendor, registry, soc0 = sensor_fixtures()
        files = {}
        for name, body in vendor.items():
            files["/vendor/etc/sensors/" + name] = body
        for name, body in registry.items():
            files["/mnt/vendor/persist/sensors/registry/" + name] = body
        for name, value in soc0.items():
            files["/sys/devices/soc0/" + name] = (value + "\n").encode()
        ours = sensorpack.build_pack(vendor, registry, soc0)
        self.assertEqual(ours, reference.pack(files))

    def test_rejects_wrong_soc_and_missing_vendor(self):
        vendor, registry, soc0 = sensor_fixtures()
        bad = dict(soc0, soc_id="999")
        with self.assertRaises(sensorpack.SensorPackError):
            sensorpack.build_pack(vendor, registry, bad)
        incomplete = {k: v for k, v in vendor.items() if k != "config/json.lst"}
        with self.assertRaises(sensorpack.SensorPackError):
            sensorpack.build_pack(incomplete, registry, soc0)
        with self.assertRaises(sensorpack.SensorPackError):
            sensorpack.unpack(b"not a sensor pack")

    def test_ext4_persist_reader(self):
        _, registry, _ = sensor_fixtures()
        inner = {k[len("registry/"):]: v for k, v in registry.items() if k.startswith("registry/")}
        metadata = {k: v for k, v in registry.items() if not k.startswith("registry/")}
        image = make_ext4_persist(inner, metadata)
        parsed = sensorpack.registry_from_persist(image)
        self.assertEqual(parsed, registry)
        self.assertEqual(len(parsed), 62)
        with self.assertRaises(sensorpack.SensorPackError):
            sensorpack.registry_from_persist(b"x" * 8192)

    def test_ext4_reader_matches_repository_parser(self):
        source = REPO / "y700_sdhc/make_y700_sensor_pack.py"
        if not source.is_file():
            self.skipTest("repository checkout without the reference parser")
        spec = importlib.util.spec_from_file_location("reference_persist", source)
        reference = importlib.util.module_from_spec(spec)
        spec.loader.exec_module(reference)
        _, registry, _ = sensor_fixtures()
        inner = {k[len("registry/"):]: v for k, v in registry.items() if k.startswith("registry/")}
        metadata = {k: v for k, v in registry.items() if not k.startswith("registry/")}
        image = make_ext4_persist(inner, metadata)
        theirs = reference.Persist(image).registry()
        prefix = sensorpack.REGISTRY_PREFIX + "/"
        self.assertEqual(sensorpack.registry_from_persist(image),
                         {k[len(prefix):]: v for k, v in theirs.items()})


class DeviceTests(unittest.TestCase):
    def test_parse_adb_devices(self):
        text = (
            "List of devices attached\n"
            "* daemon not running; starting now at tcp:5037\n"
            "SERIAL1\tdevice product:erhai model:TB322FC device:erhai transport_id:1\n"
            "SERIAL2\tunauthorized usb:1-1\n"
            "SERIAL3\toffline\n"
        )
        found = devices.parse_adb_devices(text)
        self.assertEqual([(d.serial, d.mode, d.state) for d in found],
                         [("SERIAL1", "adb", "ok"),
                          ("SERIAL2", "adb", "unauthorized"),
                          ("SERIAL3", "adb", "offline")])

    def test_parse_fastboot_devices(self):
        found = devices.parse_fastboot_devices("SERIAL1\tfastboot\n\n")
        self.assertEqual([(d.serial, d.mode) for d in found], [("SERIAL1", "fastboot")])

    def test_parse_ioreg_usb(self):
        text = (
            "+-o USB2.0 Hub@00100000  <class IOUSBHostDevice, id 0x1>\n"
            "  | {\n"
            '  |   "idVendor" = 1507\n'
            '  |   "idProduct" = 2352\n'
            "  | }\n"
            "+-o QUSB_BULK@00200000  <class IOUSBHostDevice, id 0x2>\n"
            "  | {\n"
            '  |   "USB Serial Number" = "EDLSERIAL"\n'
            '  |   "idVendor" = 1478\n'
            '  |   "idProduct" = 36872\n'
            "  | }\n"
        )
        found = devices.parse_ioreg_usb(text)
        self.assertEqual(len(found), 1)
        self.assertEqual(found[0].serial, "EDLSERIAL")
        self.assertEqual(found[0].mode, "edl")

    def test_parse_sysfs_usb(self):
        with tempfile.TemporaryDirectory() as folder:
            base = Path(folder)
            entry = base / "1-1"
            entry.mkdir()
            (entry / "idVendor").write_text("05c6\n")
            (entry / "idProduct").write_text("9008\n")
            (entry / "serial").write_text("ABCD\n")
            other = base / "1-2"
            other.mkdir()
            (other / "idVendor").write_text("05c6\n")
            (other / "idProduct").write_text("9009\n")
            found = devices.parse_sysfs_usb(base)
            self.assertEqual([(d.serial, d.mode) for d in found], [("ABCD", "edl")])

    def test_select_rules(self):
        adb = devices.Device("A", "adb")
        fast = devices.Device("F", "fastboot")
        edl_dev = devices.Device("E", "edl")
        unauth = devices.Device("U", "adb", "unauthorized")
        self.assertEqual(devices.select([adb, fast, edl_dev]), adb)
        self.assertEqual(devices.select([unauth, fast]), fast)
        self.assertEqual(devices.select([edl_dev], "edl"), edl_dev)
        with self.assertRaises(devices.DeviceError):
            devices.select([unauth])
        with self.assertRaises(devices.DeviceError):
            devices.select([devices.Device("A", "adb"), devices.Device("B", "adb")])
        with self.assertRaises(devices.DeviceError):
            devices.select([adb], serial="ZZ")


class AcquisitionTests(unittest.TestCase):
    def setUp(self):
        self.temp = tempfile.TemporaryDirectory()
        self.addCleanup(self.temp.cleanup)
        self.root = Path(self.temp.name)
        self.bin = self.root / "bin"
        self.bin.mkdir()

    def _write_adb_fixture(self, uid: str = "0", su: bool = True) -> tuple[Path, Path]:
        vendor, registry, soc0 = sensor_fixtures()
        fixture = self.root / "fixture"
        vendor_root = fixture / "vendor/etc/sensors"
        for name, body in vendor.items():
            path = vendor_root / name
            path.parent.mkdir(parents=True, exist_ok=True)
            path.write_bytes(body)
        registry_root = fixture / "mnt/vendor/persist/sensors/registry"
        for name, body in registry.items():
            path = registry_root / name
            path.parent.mkdir(parents=True, exist_ok=True)
            path.write_bytes(body)
        soc_root = fixture / "sys/devices/soc0"
        soc_root.mkdir(parents=True)
        for name, value in soc0.items():
            (soc_root / name).write_text(value + "\n")
        config = {
            "devices": "List of devices attached\nSERIAL123\tdevice model:TB322FC\n",
            "serials": ["SERIAL123"],
            "uid": uid,
            "su": su,
            "root": str(fixture),
            "props": {
                "ro.product.model": "TB322FC",
                "ro.product.device": "erhai",
                "ro.build.display.id": "ZUXOS 1.1.11.120",
                "ro.build.version.release": "16",
                "ro.board.platform": "sun",
            },
        }
        config_path = self.root / "adb.json"
        config_path.write_text(json.dumps(config))
        return config_path, fixture

    def test_adb_acquisition_end_to_end(self):
        adb = write_tool(self.bin, "adb", FAKE_ADB)
        config, _ = self._write_adb_fixture()
        out = self.root / "sensors-out"
        with mock.patch.dict(os.environ, {"FAKE_ADB_CONFIG": str(config)}):
            code = cli.main(["sensors", "--out", str(out), "--via", "adb",
                             "--serial", "SERIAL123", "--adb", str(adb)])
        self.assertEqual(code, 0)
        manifest = json.loads((out / "manifest.json").read_text())
        self.assertEqual(manifest["acquired_via"], "adb")
        self.assertEqual(manifest["device"]["model"], "TB322FC")
        self.assertEqual(manifest["soc0_source"], "device")
        self.assertEqual(manifest["pack"]["entries"], len(sensorpack.unpack((out / "erhai-sensors.pack").read_bytes())))
        pack = sensorpack.unpack((out / "erhai-sensors.pack").read_bytes())
        self.assertEqual(pack["/sys/devices/soc0/soc_id"], b"618\n")
        self.assertTrue((out / "vendor/etc/sensors/config/json.lst").is_file())
        self.assertTrue((out / "persist/sensors/registry/registry/group_00.json").is_file())
        if os.name != "nt":
            self.assertEqual(oct((out / "erhai-sensors.pack").stat().st_mode & 0o777), "0o600")

    def test_adb_acquisition_uses_su(self):
        adb = write_tool(self.bin, "adb", FAKE_ADB)
        config, _ = self._write_adb_fixture(uid="2000", su=True)
        out = self.root / "sensors-su"
        with mock.patch.dict(os.environ, {"FAKE_ADB_CONFIG": str(config)}):
            code = cli.main(["sensors", "--out", str(out), "--via", "adb",
                             "--adb", str(adb), "--serial", "SERIAL123"])
        self.assertEqual(code, 0)
        self.assertTrue((out / "erhai-sensors.pack").is_file())

    def test_adb_without_root_fails(self):
        adb = write_tool(self.bin, "adb", FAKE_ADB)
        config, _ = self._write_adb_fixture(uid="2000", su=False)
        out = self.root / "sensors-noroot"
        with mock.patch.dict(os.environ, {"FAKE_ADB_CONFIG": str(config)}):
            code = cli.main(["sensors", "--out", str(out), "--via", "adb",
                             "--adb", str(adb), "--serial", "SERIAL123"])
        self.assertEqual(code, 1)
        self.assertFalse((out / "erhai-sensors.pack").exists())

    def _fastboot_fixture(self):
        fastboot = write_tool(self.bin, "fastboot", FAKE_FASTBOOT)
        qdl = write_tool(self.bin, "qdl", FAKE_QDL)
        _, registry, _ = sensor_fixtures()
        inner = {k[len("registry/"):]: v for k, v in registry.items() if k.startswith("registry/")}
        metadata = {k: v for k, v in registry.items() if not k.startswith("registry/")}
        persist = make_ext4_persist(inner, metadata)
        persist_sectors = len(persist) // BLOCK
        first = 100
        gpt = make_gpt_head(first, persist_sectors)
        gpt_path = self.root / "gpt.bin"
        gpt_path.write_bytes(gpt)
        persist_path = self.root / "persist-fixture.img"
        persist_path.write_bytes(persist)
        edl_marker = self.root / "edl.marker"
        fastboot_config = self.root / "fastboot.json"
        fastboot_config.write_text(json.dumps({
            "devices": "SER-FAST\tfastboot\n",
            "serials": ["SER-FAST"],
            "edl_marker": str(edl_marker),
        }))
        qdl_log = self.root / "qdl.log"
        qdl_config = self.root / "qdl.json"
        qdl_config.write_text(json.dumps({
            "log": str(qdl_log),
            "gpt_address": "0/0+6",
            "persist_address": f"0/{first}+{persist_sectors}",
            "gpt_file": str(gpt_path),
            "persist_file": str(persist_path),
        }))
        return fastboot, qdl, edl_marker, fastboot_config, qdl_config, qdl_log

    def test_fastboot_auto_edl_acquisition(self):
        fastboot, qdl, marker, fb_config, qdl_config, qdl_log = self._fastboot_fixture()
        vendor_dir = self.root / "vendor"
        vendor, _, _ = sensor_fixtures()
        for name, body in vendor.items():
            path = vendor_dir / "etc/sensors" / name
            path.parent.mkdir(parents=True, exist_ok=True)
            path.write_bytes(body)
        programmer = self.root / "prog_firehose_tb322fc.melf"
        programmer.write_bytes(b"firehose")
        out = self.root / "sensors-edl"

        def fake_detect_edl():
            if marker.exists():
                return [devices.Device(marker.read_text().strip() or "SER-FAST", "edl")]
            return []

        env = {
            "FAKE_FASTBOOT_CONFIG": str(fb_config),
            "FAKE_QDL_CONFIG": str(qdl_config),
        }
        with mock.patch.dict(os.environ, env), \
                mock.patch.object(devices, "detect_adb", return_value=[]), \
                mock.patch.object(devices, "detect_edl", fake_detect_edl):
            code = cli.main([
                "sensors", "--out", str(out), "--via", "fastboot",
                "--fastboot", str(fastboot), "--qdl", str(qdl),
                "--programmer", str(programmer), "--vendor", str(vendor_dir),
            ])
        self.assertEqual(code, 0)
        manifest = json.loads((out / "manifest.json").read_text())
        self.assertEqual(manifest["acquired_via"], "fastboot-edl")
        self.assertEqual(manifest["registry_source"], "persist-ext4")
        self.assertEqual(manifest["vendor_source"], "directory")
        self.assertEqual(manifest["soc0_source"], "known-tb322fc")
        self.assertTrue(marker.exists(), "fastboot oem edl was not called")
        calls = [json.loads(line) for line in qdl_log.read_text().splitlines()]
        self.assertEqual(len(calls), 2)
        self.assertIn("read", calls[0])
        self.assertEqual(calls[0][calls[0].index("read") + 1], "0/0+6")
        persist_sectors = len((self.root / "persist-fixture.img").read_bytes()) // BLOCK
        self.assertEqual(calls[1][calls[1].index("read") + 1], f"0/100+{persist_sectors}")
        self.assertFalse((out / "persist.img").exists())
        pack = sensorpack.unpack((out / "erhai-sensors.pack").read_bytes())
        self.assertIn("/mnt/vendor/persist/sensors/registry/registry/group_00.json", pack)

    def test_edl_without_vendor_is_refused(self):
        programmer = self.root / "prog.melf"
        programmer.write_bytes(b"x")
        out = self.root / "sensors-novendor"
        errors = io.StringIO()
        with mock.patch.object(devices, "detect_all", return_value=[devices.Device("9008", "edl")]), \
                mock.patch.object(edl, "read_persist", side_effect=AssertionError), redirect_stderr(errors):
            code = cli.main(["sensors", "--out", str(out), "--via", "edl",
                             "--programmer", str(programmer)])
        self.assertEqual(code, 1)
        self.assertIn("--vendor", errors.getvalue())
        self.assertFalse(out.exists())

    def test_gpt_parser(self):
        head = make_gpt_head(100, 32)
        self.assertEqual(edl.parse_gpt_persist(head), (100, 32))
        self.assertIsNone(edl.parse_gpt_persist(b"\0" * (6 * BLOCK)))

    def test_edl_falls_back_to_partition_name(self):
        qdl = write_tool(self.bin, "qdl", FAKE_QDL)
        programmer = self.root / "prog.melf"
        programmer.write_bytes(b"firehose")
        persist = self.root / "fallback-persist.img"
        persist.write_bytes(b"P" * BLOCK)
        config = self.root / "qdl-fallback.json"
        config.write_text(json.dumps({
            "log": str(self.root / "qdl-fallback.log"),
            "gpt_address": "never-gpt",
            "persist_address": "0/persist",
            "gpt_file": str(self.root / "unused.bin"),
            "persist_file": str(persist),
        }))
        out = self.root / "persist-out.img"
        with mock.patch.dict(os.environ, {"FAKE_QDL_CONFIG": str(config)}):
            result = edl.read_persist(out, programmer=programmer, qdl=str(qdl), log=lambda *_: None)
        self.assertEqual(result, out)
        self.assertEqual(out.read_bytes(), b"P" * BLOCK)
        calls = [json.loads(line) for line in (self.root / "qdl-fallback.log").read_text().splitlines()]
        self.assertEqual(len(calls), 2)
        self.assertEqual(calls[0][calls[0].index("read") + 1], "0/0+6")
        self.assertEqual(calls[1][calls[1].index("read") + 1], "0/persist")

    def test_usable_serial(self):
        self.assertEqual(sensors.usable_serial("ABC123"), "ABC123")
        self.assertIsNone(sensors.usable_serial("9008"))
        self.assertIsNone(sensors.usable_serial("COM7"))
        self.assertIsNone(sensors.usable_serial(""))


class PackagingTests(unittest.TestCase):
    def setUp(self):
        self.temp = tempfile.TemporaryDirectory()
        self.addCleanup(self.temp.cleanup)
        self.root = Path(self.temp.name)
        vendor, registry, soc0 = sensor_fixtures()
        self.pack = sensorpack.build_pack(vendor, registry, soc0)
        self.candidate = self.root / "candidate"
        darwin = self.candidate / "EFI/DARWIN"
        darwin.mkdir(parents=True)
        self._set_boot(candidate_boot())

    def _set_boot(self, boot):
        darwin = self.candidate / "EFI/DARWIN"
        self.boot = boot
        (darwin / "BOOT.BIN").write_bytes(self.boot)
        (darwin / "erhai-sensors.pack").write_bytes(self.pack)
        (self.candidate / "boot-args.txt").write_text("ys=1 sm8750-gpu=2\n")
        (self.candidate / "SHA256SUMS").write_text(
            f"{sha256(self.boot)}  EFI/DARWIN/BOOT.BIN\n"
            f"{sha256(self.pack)}  EFI/DARWIN/erhai-sensors.pack\n"
        )

    def _make_inputs(self, boot=None, extra=None) -> Path:
        inputs = self.root / "inputs.zip"
        payload = {
            "shared/EFI/DARWIN/BOOT.BIN": self.boot if boot is None else boot,
            "system/header.bin": b"H" * 128,
            **(extra or {}),
        }
        manifest = {
            "model": "TB322FC",
            "kind": "stock-install-inputs",
            "directly_flashable": False,
            "device_writes": False,
            "requires_unlocked_bl": True,
            "system_logical_bytes": 208718004224,
            "sha256": {name: sha256(data) for name, data in payload.items()},
        }
        with zipfile.ZipFile(inputs, "x", zipfile.ZIP_DEFLATED) as archive:
            archive.writestr("manifest.json", json.dumps(manifest))
            for name, data in payload.items():
                archive.writestr(name, data)
        return inputs

    def _pack_args(self, kind, out, inputs):
        args = ["pack", kind, "--candidate", str(self.candidate),
                "--out-dir" if kind == "all" else "--out", str(out)]
        if kind != "ota":
            args += ["--inputs", str(inputs)]
        return args

    def test_current_default_and_explicit_history(self):
        for version in ("0.14.9", "0.15.0", "0.17.0", "0.17.1"):
            self._set_boot(candidate_boot(version, revision="abcdef012345"))
            inputs = self._make_inputs()
            for kind in ("ota", "full", "all"):
                argv = self._pack_args(kind, self.root / "unused", inputs) + ["--json"]
                if version != "0.17.1":
                    argv += ["--version", version]
                with self.subTest(version=version, kind=kind), mock.patch.object(packaging, "_write_zip") as writer:
                    output = io.StringIO()
                    with redirect_stdout(output):
                        self.assertEqual(cli.main(argv), 0)
                    self.assertEqual(writer.call_count, 2 if kind == "all" else 1)
                    result = json.loads(output.getvalue())
                    for manifest in (result.values() if kind == "all" else [result]):
                        self.assertEqual(manifest["toolkit_version"], "1.3.0")
                        self.assertEqual(manifest["version"], version)
                        self.assertEqual(manifest["boot"]["sha256"], sha256(self.boot))
            inputs.unlink()

    def test_verify_candidate_is_read_only(self):
        self._set_boot(candidate_boot("0.17.1"))
        argv = ["verify-candidate", "--candidate", str(self.candidate), "--expected-sha256"]
        before = {p: p.read_bytes() for p in self.root.rglob("*") if p.is_file()}
        with mock.patch.object(devices, "detect_all", side_effect=AssertionError), \
                mock.patch.object(subprocess, "run", side_effect=AssertionError), \
                mock.patch.object(packaging, "_write_zip", side_effect=AssertionError):
            output = io.StringIO()
            with redirect_stdout(output):
                self.assertEqual(cli.main(argv + [sha256(self.boot)]), 0)
            self.assertIn("KC/DT", output.getvalue())
            self.assertIn("输入预检", output.getvalue())
            self.assertIn("未验证完整镜像", output.getvalue())
            self.assertEqual(cli.main(argv + ["0" * 64]), 1)
            self.assertEqual(cli.main(argv + [sha256(self.boot), "--version", "0.15.0"]), 1)
            self.assertEqual(cli.main(argv + [sha256(self.boot), "--version", "1.3.0"]), 1)
            self.assertEqual({p: p.read_bytes() for p in self.root.rglob("*") if p.is_file()}, before)
            self._set_boot(candidate_boot("0.17.0"))
            self.assertEqual(cli.main(argv + [sha256(self.boot)]), 1)
            self.assertEqual(cli.main(argv + [sha256(self.boot), "--version", "0.17.0"]), 0)
            self._set_boot(candidate_boot())
            self.assertEqual(cli.main(argv + [sha256(self.boot)]), 1)
            self.assertEqual(cli.main(argv + [sha256(self.boot), "--version", "0.15.0"]), 0)

    def test_unresolved_local_dependency_is_refused_for_any_consumer(self):
        size, tree, _, _ = packaging.validate_boot(self.boot)
        dt = self.boot[1040 + size:1040 + size + tree]
        rows = plistlib.loads(self.boot[1040:1040 + size])["_PrelinkInfoDictionary"]
        argv = ["verify-candidate", "--candidate", str(self.candidate), "--version", "0.15.0", "--expected-sha256"]
        for owner in (rows[0]["CFBundleIdentifier"], "com.apple.example"):
            for provider, expected in (("org.erhai.driver.Missing", 1), (rows[1]["CFBundleIdentifier"], 0)):
                with self.subTest(owner=owner, provider=provider):
                    libs = {provider: "0.15.0", "com.apple.kernel": "1.0"}
                    if owner.startswith("org.erhai.driver."):
                        updated = [dict(rows[0], OSBundleLibraries=libs), *rows[1:]]
                    else:
                        updated = [*rows, dict(CFBundleIdentifier=owner, OSBundleLibraries=libs)]
                    self._set_boot(make_boot_bin(plistlib.dumps({"_PrelinkInfoDictionary": updated}), dt))
                    errors = io.StringIO()
                    with redirect_stderr(errors):
                        self.assertEqual(cli.main(argv + [sha256(self.boot)]), expected)
                    if expected:
                        self.assertIn(provider, errors.getvalue())

    def test_boot_shape_and_driver_version_checks(self):
        with self.assertRaisesRegex(packaging.PackageError, "四段"):
            packaging.validate_boot(b"\0" * 2048)
        with self.assertRaisesRegex(packaging.PackageError, "长度"):
            packaging.validate_boot(self.boot[:-1])
        size, tree, _, _ = packaging.validate_boot(self.boot)
        dt = self.boot[1040 + size:1040 + size + tree]
        rows = plistlib.loads(self.boot[1040:1040 + size])["_PrelinkInfoDictionary"]
        for changed in (rows[:-1], rows + [rows[0]], [*rows[:-1], rows[0]],
                        [dict(rows[0], OSBundleCompatibleVersion="0.17.0"), *rows[1:]],
                        [dict(rows[0], OSBundleLibraries={rows[1]["CFBundleIdentifier"]: "0.17.0"}), *rows[1:]],
                        [dict(rows[0], OSBundleCompatibleVersion="0.17.1"), *rows[1:]],
                        [dict(rows[0], OSBundleLibraries={rows[1]["CFBundleIdentifier"]: "0.17.1"}), *rows[1:]]):
            self._set_boot(make_boot_bin(plistlib.dumps({"_PrelinkInfoDictionary": changed}), dt))
            with self.assertRaisesRegex(packaging.PackageError, "KC"):
                packaging.load_candidate(self.candidate)

    def test_mixed_or_missing_identity_stops_before_writing(self):
        for boot in (make_boot_bin(), candidate_boot(copies=2), candidate_boot(revision="ABCDEF012345"),
                     candidate_boot("0.16.0"), candidate_boot("0.17.2"), candidate_boot("1.3.0"),
                     candidate_boot("0.17.0", driver="0.15.0"), candidate_boot("0.17.1", driver="0.15.0"),
                     candidate_boot("0.17.1", driver="0.17.0"), candidate_boot("0.17.0", driver="0.17.1")):
            self._set_boot(boot)
            with self.assertRaises(packaging.PackageError):
                packaging.load_candidate(self.candidate)

    def _refuse_pack(self, kind, inputs, options, reason):
        out = self.root / kind
        errors = io.StringIO()
        with mock.patch.object(packaging, "_write_zip") as writer, redirect_stderr(errors):
            self.assertEqual(cli.main(self._pack_args(kind, out, inputs) + options), 1)
            writer.assert_not_called()
        self.assertIn(reason, errors.getvalue())
        self.assertFalse(out.exists())

    def test_no_implicit_history_or_relabel_for_any_pack_command(self):
        for old in ("0.17.0", "0.15.0", "0.14.9"):
            self._set_boot(candidate_boot(old))
            with self.assertRaises(packaging.PackageError):
                packaging.load_candidate(self.candidate).package_version(None)
            inputs = self._make_inputs()
            for kind in ("ota", "full", "all"):
                for options in ([], ["--version", "0.17.1"], ["--version", "1.3.0"], ["--version", ""]):
                    with self.subTest(old=old, kind=kind, options=options):
                        self._refuse_pack(kind, inputs, options, "BOOT.BIN")
            inputs.unlink()
        self._set_boot(candidate_boot("0.17.1"))
        inputs = self._make_inputs()
        for kind in ("ota", "full", "all"):
            self._refuse_pack(kind, inputs, ["--version", "1.3.0"], "BOOT.BIN")
        inputs.unlink()

    def test_cli_pack_defaults_require_stable_candidate_version(self):
        parser = cli.build_parser()
        for kind in ("ota", "full", "all"):
            args = parser.parse_args(self._pack_args(kind, self.root / "unused", self.root / "inputs"))
            with self.subTest(kind=kind):
                self.assertEqual(args.pack_version, DEFAULT_PACKAGE_VERSION)

    def test_mixed_shared_boot_stops_before_either_write(self):
        for outer, shared in (("0.17.1", "0.17.0"), ("0.17.0", "0.17.1"), ("0.17.1", "0.15.0"),
                              ("0.15.0", "0.17.1"), ("0.17.0", "0.15.0"), ("0.15.0", "0.17.0"),
                              ("0.14.9", "0.15.0")):
            self._set_boot(candidate_boot(outer))
            inputs = self._make_inputs(boot=candidate_boot(shared))
            for kind in ("full", "all"):
                with self.subTest(outer=outer, shared=shared, kind=kind):
                    options = [] if outer == "0.17.1" else ["--version", outer]
                    self._refuse_pack(kind, inputs, options, "首装输入的 BOOT.BIN")
            inputs.unlink()

    def test_candidate_rejects_invalid_directory_with_matching_checksums(self):
        raw = bytearray(self.pack)
        struct.pack_into("<Q", raw, 32, 1)  # root directory's data offset
        count, names = struct.unpack_from("<II", raw, 8)
        struct.pack_into("<I", raw, 24, sum(raw[32:32 + 24 * count + names]))
        self.pack = bytes(raw)
        self._set_boot(candidate_boot("0.17.1"))
        with self.assertRaisesRegex(packaging.PackageError, "erhai-sensors.pack 无效"):
            packaging.load_candidate(self.candidate)

    def test_017_instructions_are_host_only(self):
        for version in ("0.17.0", "0.17.1"):
            for text in (packaging._ota_readme(version, "test", True).decode(),
                         packaging._full_readme(version, "test", True, "inputs.zip").decode(),
                         release._release_notes(version, None, "0" * 64, "example.zip")):
                self.assertIn("实机", text)
                self.assertNotIn("y700-ota apply", text)
                self.assertNotIn("y700-ota rollback", text)

    def test_candidate_checksums_are_unambiguous(self):
        sums = self.candidate / "SHA256SUMS"
        original = sums.read_text()
        for text in ("", original.splitlines()[0], original + original,
                     "z" * 64 + "  other\n" + original):
            sums.write_text(text)
            with self.subTest(text=text), self.assertRaises(packaging.PackageError):
                packaging.load_candidate(self.candidate)

    def test_sensor_override_alias_still_checks_digest(self):
        actual = self.candidate / "EFI/DARWIN/erhai-sensors.pack"
        alias = self.root / "other.pack"
        os.link(actual, alias)
        sums = self.candidate / "SHA256SUMS"
        sums.write_text(sums.read_text().replace(sha256(self.pack), "0" * 64))
        for path in (actual, alias):
            with self.subTest(path=path), self.assertRaises(packaging.PackageError):
                packaging.load_candidate(self.candidate, path)
        separate = self.root / "separate.pack"
        separate.write_bytes(self.pack)
        self.assertEqual(packaging.load_candidate(self.candidate, separate).sensors, self.pack)

    def test_stock_input_policy_and_manifest_are_checked(self):
        folder = self.root / "source"
        with zipfile.ZipFile(self._make_inputs()) as archive:
            archive.extractall(folder)
        manifest = folder / "manifest.json"
        source = manifest.read_text()
        self.assertEqual(packaging.load_inputs_archive(folder)[1]["model"], "TB322FC")
        for key, value in (("model", "unknown"), ("device_writes", True), ("directly_flashable", True),
                           ("requires_unlocked_bl", False), ("sha256", {"fake": "0" * 64})):
            manifest.write_text(json.dumps({**json.loads(source), key: value}))
            with self.subTest(key=key), self.assertRaises(packaging.PackageError):
                packaging.load_inputs_archive(folder)
        manifest.write_text('{"model":"unknown",' + source[1:])
        with self.assertRaises(packaging.PackageError):
            packaging.load_inputs_archive(folder)
        manifest.write_text(source)
        (folder / "system/header.bin").write_bytes(b"I" * 128)
        with self.assertRaisesRegex(packaging.PackageError, "摘要不符"):
            packaging.load_inputs_archive(folder)

    def test_reject_ambiguous_input_names_and_prefixes(self):
        self._set_boot(candidate_boot("0.17.1"))
        for name in ("../other", "C:/other", r"dir\file", "/file", "system/HEADER.bin", "a//b"):
            path = self._make_inputs(extra={name: b"x"})
            with self.subTest(name=name), self.assertRaises(packaging.PackageError):
                packaging.load_inputs_archive(path)
            path.unlink()
        inputs = self._make_inputs()
        for prefix in ("../outside", r"..\outside", "D:drive"):
            with self.subTest(prefix=prefix), mock.patch.object(packaging, "_write_zip") as writer:
                self.assertEqual(cli.main(["pack", "all", "--candidate", str(self.candidate),
                                           "--inputs", str(inputs), "--out-dir", str(self.root / "both"),
                                           "--prefix", prefix]), 1)
                writer.assert_not_called()

    def test_failed_exclusive_open_does_not_remove_another_file(self):
        out = self.root / "raced.zip"
        out.write_bytes(b"other")
        # A different process wins between the existence check and open("x").
        with mock.patch.object(Path, "exists", return_value=False), self.assertRaises(FileExistsError):
            packaging._write_zip(out, {})
        self.assertEqual(out.read_bytes(), b"other")

    def test_readback_failure_does_not_unlink_replaced_output(self):
        out = self.root / "replaced.zip"

        def replace(archive):
            archive.close()  # Windows does not rename an open ZIP.
            out.rename(self.root / "original.zip")
            out.write_bytes(b"other")
            return "bad"

        with mock.patch.object(zipfile.ZipFile, "testzip", autospec=True, side_effect=replace), \
                self.assertRaises(packaging.PackageError):
            packaging._write_zip(out, {})
        self.assertEqual(out.read_bytes(), b"other")

    def test_inputs_paths_keep_the_callers_working_directory(self):
        repo = self.root / "checkout"
        (repo / "y700_build").mkdir(parents=True)
        (repo / "y700_build/full.py").touch()
        previous = Path.cwd()
        os.chdir(self.root)
        self.addCleanup(os.chdir, previous)
        with mock.patch.object(subprocess, "run", return_value=subprocess.CompletedProcess([], 1, "", "fake")) as run:
            with self.assertRaisesRegex(packaging.PackageError, "fake"):
                packaging.generate_inputs_archive("checkout", gpt=["gpt"], disk="disk", stock="stock",
                                                  board="board", output="output", log=lambda *_: None)
        argv = run.call_args.args[0]
        self.assertEqual(argv[2], str(Path.cwd() / "checkout/y700_build/full.py"))
        for name in ("gpt", "disk", "stock", "board", "output"):
            self.assertEqual(argv[argv.index("--" + name) + 1], str(Path.cwd() / name))

    def test_ota_package(self):
        tool = self.root / "y700-ota"
        tool.write_bytes(b"#!/bin/sh\nexit 0\n")
        tool.chmod(0o755)
        (self.root / "y700-ota-LICENSE.txt").write_text("license\n")
        out = self.root / "ota.zip"
        code = cli.main(["pack", "ota", "--candidate", str(self.candidate),
                         "--out", str(out), "--ota-tool", str(tool), "--version", "v0.15.0-test"])
        self.assertEqual(code, 0)
        with zipfile.ZipFile(out) as archive:
            names = set(archive.namelist())
            self.assertIn("EFI/DARWIN/BOOT.BIN", names)
            self.assertIn("EFI/DARWIN/erhai-sensors.pack", names)
            self.assertIn("boot-args.txt", names)
            self.assertIn("tools/y700-ota", names)
            self.assertIn("tools/y700-ota-LICENSE.txt", names)
            self.assertIn("README.md", names)
            self.assertIn("SHA256SUMS", names)
            manifest = json.loads(archive.read("manifest.json"))
            self.assertEqual(manifest["kind"], "ota")
            self.assertEqual(manifest["version"], "v0.15.0-test")
            self.assertEqual(manifest["boot"]["sha256"], sha256(self.boot))
            sums = {}
            for line in archive.read("SHA256SUMS").decode().splitlines():
                digest, name = line.split("  ", 1)
                sums[name] = digest
            for name, digest in sums.items():
                self.assertEqual(sha256(archive.read(name)), digest, name)
            self.assertNotIn("manifest.json", sums)
            self.assertNotIn("SHA256SUMS", sums)
            self.assertEqual(oct(archive.getinfo("tools/y700-ota").external_attr >> 16 & 0o777), "0o755")

    def test_full_package(self):
        inputs = self._make_inputs()
        out = self.root / "full.zip"
        code = cli.main(["pack", "full", "--candidate", str(self.candidate),
                         "--out", str(out), "--inputs", str(inputs), "--version", "v0.15.0-test"])
        self.assertEqual(code, 0)
        with zipfile.ZipFile(out) as archive:
            names = set(archive.namelist())
            self.assertIn("stock-install/manifest.json", names)
            self.assertIn("stock-install/system/header.bin", names)
            self.assertIn("EFI/DARWIN/BOOT.BIN", names)
            manifest = json.loads(archive.read("manifest.json"))
            self.assertEqual(manifest["kind"], "full-from-zero")
            self.assertEqual(manifest["stock_install"]["files"], 3)
            self.assertFalse(manifest["directly_flashable"])

    def test_full_package_requires_inputs(self):
        self._set_boot(candidate_boot("0.17.1"))
        out = self.root / "full-missing.zip"
        previous = os.getcwd()
        os.chdir(self.root)
        try:
            with mock.patch.object(release, "find_repo_root", return_value=self.candidate):
                code = cli.main(["pack", "full", "--candidate", str(self.candidate), "--out", str(out)])
        finally:
            os.chdir(previous)
        self.assertEqual(code, 1)
        self.assertFalse(out.exists())

    def test_sensor_override_and_pack_all(self):
        inputs = self._make_inputs()
        out_dir = self.root / "dist"
        code = cli.main(["pack", "all", "--candidate", str(self.candidate),
                         "--out-dir", str(out_dir), "--inputs", str(inputs),
                         "--sensors", str(self.candidate / "EFI/DARWIN/erhai-sensors.pack"),
                         "--version", "v0.15.0-test"])
        self.assertEqual(code, 0)
        self.assertTrue((out_dir / "TB322FC-TurnipMetal-03-v0.15.0-test-OTA.zip").is_file())
        self.assertTrue((out_dir / "TB322FC-TurnipMetal-03-v0.15.0-test-full.zip").is_file())

    def test_candidate_validation(self):
        bad = self.root / "bad"
        (bad / "EFI/DARWIN").mkdir(parents=True)
        (bad / "EFI/DARWIN/BOOT.BIN").write_bytes(b"\0" * 2048)
        (bad / "EFI/DARWIN/erhai-sensors.pack").write_bytes(self.pack)
        with self.assertRaisesRegex(packaging.PackageError, "四段"):
            packaging.load_candidate(bad)
        mismatch = self.root / "mismatch"
        shutil.copytree(self.candidate, mismatch)
        (mismatch / "EFI/DARWIN/erhai-sensors.pack").write_bytes(self.pack[:-1] + b"\1")
        with self.assertRaises(packaging.PackageError):
            packaging.load_candidate(mismatch)

    def test_existing_output_is_refused(self):
        self._set_boot(candidate_boot("0.17.1"))
        out = self.root / "exists.zip"
        out.write_bytes(b"keep")
        code = cli.main(["pack", "ota", "--candidate", str(self.candidate), "--out", str(out)])
        self.assertEqual(code, 1)
        self.assertEqual(out.read_bytes(), b"keep")


class ReleaseTests(unittest.TestCase):
    def test_no_release_relabel(self):
        with tempfile.TemporaryDirectory() as folder:
            out = Path(folder) / "dist"
            for version, tag in (("1.2.0", None), ("0.15.0", None), ("0.17.0", None), ("0.17.1", None), ("1.0.0", None),
                                 ("0.17.2", None), ("1.3.0", "v0.17.2"), ("1.3.0", "v1.0.0"), ("1.3.0", "v0.17.1"), ("0.17.1", "v0.17.0"),
                                 ("0.17.1", "v0.15.0"), ("../0.17.1", None),
                                 ("v0.15.0-test", "v0.15.0-test"), ("", None)):
                with self.subTest(version=version, tag=tag), self.assertRaises(release.ReleaseError):
                    release.build_release(out, version, tag=tag, log=None)
                self.assertFalse(out.exists())

    def test_offline_verification(self):
        with tempfile.TemporaryDirectory() as folder:
            dist = Path(folder) / "dist"
            result = release.build_release(dist, log=None)
            path = Path(result["archive"])
            digest = sha256(path.read_bytes())
            argv = ["verify-release", str(path), "--expected-sha256"]
            with mock.patch.object(devices, "detect_all", side_effect=AssertionError), \
                    mock.patch.object(subprocess, "run", side_effect=AssertionError):
                self.assertEqual(cli.main(argv + [digest]), 0)
                for wrong in ("", "0" * 64, "g" * 64, digest[:63]):
                    self.assertEqual(cli.main(argv + [wrong]), 1)
                self.assertEqual(cli.main(argv + [digest, "--version", "0.15.0"]), 1)
                for target in (path, dist / (path.name + ".sha256"), dist / "SHA256SUMS"):
                    original = target.read_bytes()
                    target.write_bytes(original[:-2])
                    self.assertEqual(cli.main(argv + [digest]), 1)
                    target.write_bytes(original)

    def _reject_with_matching_external_digests(self, path):
        digest = sha256(path.read_bytes())
        side = path.with_name(path.name + ".sha256")
        side.write_text(f"{digest}  {path.name}\n")
        path.with_name("SHA256SUMS").write_text(
            f"{digest}  {path.name}\n{sha256(side.read_bytes())}  {side.name}\n")
        with self.assertRaises(release.ReleaseError):
            release.verify_release(path, digest)

    def test_archive_inventory_and_both_inner_checksums(self):
        with tempfile.TemporaryDirectory() as folder:
            dist = Path(folder) / "dist"
            path = Path(release.build_release(dist, log=None)["archive"])
            with zipfile.ZipFile(path) as archive:
                payload = {name: (archive.read(name), 0o644) for name in archive.namelist()}
            for name in ("SHA256SUMS", "UniToolKit/SHA256SUMS", "UniToolKit/NOTICE",
                         "UniToolKit/VERSION", "UniToolKit/../outside", "UniToolKit/extra.py"):
                with self.subTest(name=name):
                    path.unlink()
                    packaging._write_zip(path, {**payload, name: (b"changed", 0o644)})
                    self._reject_with_matching_external_digests(path)

    def test_release_rejects_repeated_or_nonregular_members(self):
        with tempfile.TemporaryDirectory() as folder:
            dist = Path(folder) / "dist"
            path = Path(release.build_release(dist, log=None)["archive"])
            with zipfile.ZipFile(path) as archive:
                data = {name: archive.read(name) for name in archive.namelist()}
            for mode in ("duplicate", "link", "executable"):
                with self.subTest(mode=mode):
                    with zipfile.ZipFile(path, "w") as z:
                        for name, content in data.items():
                            info = zipfile.ZipInfo(name)
                            info.external_attr = (stat.S_IFREG | 0o644) << 16
                            if name == "UniToolKit/VERSION":
                                if mode == "duplicate":
                                    z.writestr(info, content)
                                    with self.assertWarns(UserWarning):
                                        z.writestr(info, content)
                                    continue
                                info.external_attr = ((stat.S_IFLNK if mode == "link" else stat.S_IFREG) | 0o755) << 16
                            z.writestr(info, content)
                    self._reject_with_matching_external_digests(path)

    def test_release_archive(self):
        with tempfile.TemporaryDirectory() as folder:
            dist = Path(folder) / "dist"
            # Model the default Windows ZipInfo host marker even on Linux.
            # The writer must explicitly label the POSIX file-mode bits as UNIX.
            native_info = zipfile.ZipInfo
            class DosDefaultZipInfo(native_info):
                def __init__(self, *args, **kwargs):
                    super().__init__(*args, **kwargs)
                    self.create_system = 0
            with mock.patch.object(zipfile, "ZipInfo", DosDefaultZipInfo):
                result = release.build_release(dist, "v1.3.0", tag="v1.3.0", log=None)
            archive = Path(result["archive"])
            self.assertTrue(archive.is_file())
            self.assertEqual(archive.name, "UniToolKit-1.3.0.zip")
            self.assertTrue((dist / (archive.name + ".sha256")).is_file())
            self.assertTrue((dist / "SHA256SUMS").is_file())
            self.assertTrue((dist / "RELEASE_NOTES.md").is_file())
            self.assertIn("v1.3.0", (dist / "RELEASE_NOTES.md").read_text(encoding="utf-8"))
            recorded = (dist / "SHA256SUMS").read_text().splitlines()
            self.assertEqual(recorded[0], f"{sha256(archive.read_bytes())}  {archive.name}")
            with zipfile.ZipFile(archive) as z:
                names = z.namelist()
                self.assertIn("UniToolKit/unitoolkit/cli.py", names)
                self.assertIn("UniToolKit/README.md", names)
                # Check local links against the files available after extraction, without the checkout.
                readme = z.read("UniToolKit/README.md").decode()
                for link in re.findall(r"\]\(([^)]+)\)", readme):
                    target = link.partition("#")[0]
                    if target and not target.startswith("https://"):
                        with self.subTest(link=link):
                            self.assertIn(posixpath.normpath("UniToolKit/" + target), names)
                self.assertIn("UniToolKit/VERSION", names)
                self.assertIn("UniToolKit/SHA256SUMS", names)
                self.assertIn("UniToolKit/LICENSES/LicenseRef-MITNC-1.1.txt", names)
                self.assertIn("SHA256SUMS", names)
                self.assertEqual(z.read("UniToolKit/VERSION"), b"1.3.0\n")
                self.assertTrue(all(info.create_system == 3 and info.external_attr >> 16 == (stat.S_IFREG | 0o644)
                                    for info in z.infolist()))
                self.assertEqual(z.read("UniToolKit/NOTICE"),
                                 ((HERE if (HERE / "NOTICE").is_file() else REPO) / "NOTICE").read_bytes())
                self.assertTrue(
                    z.read("UniToolKit/LICENSES/LicenseRef-MITNC-1.1.txt").startswith(
                        b"MIT + No Capture License (MITNC-1.1)\n"
                    )
                )
                inner = {}
                for line in z.read("UniToolKit/SHA256SUMS").decode().splitlines():
                    digest, name = line.split("  ", 1)
                    inner[name] = digest
                for name, digest in inner.items():
                    self.assertEqual(sha256(z.read("UniToolKit/" + name)), digest, name)
                root = {}
                for line in z.read("SHA256SUMS").decode().splitlines():
                    digest, name = line.split("  ", 1)
                    root[name] = digest
                for name, digest in root.items():
                    self.assertEqual(sha256(z.read(name)), digest, name)
                extract = Path(folder) / "extract"
                z.extractall(extract)
            check = checksum_check()
            if check is not None:
                for directory in (extract, extract / "UniToolKit"):
                    verified = subprocess.run(
                        check, cwd=directory, capture_output=True, text=True
                    )
                    self.assertEqual(
                        verified.returncode, 0, verified.stdout + verified.stderr
                    )
            run = subprocess.run(
                [sys.executable, "-B", "-m", "unitoolkit", "version"],
                cwd=extract / "UniToolKit",
                capture_output=True,
                text=True,
            )
            self.assertEqual(run.returncode, 0, run.stderr)
            self.assertEqual(run.stdout.strip(), "UniToolKit 1.3.0")
            # Repack outside a checkout. The new zip must contain the very
            # same license, NOTICE and checksums, even without a parent repo.
            second = Path(folder) / "second"
            subprocess.run([sys.executable, "-B", "-m", "unitoolkit", "release", "--out", str(second)],
                           cwd=extract / "UniToolKit", check=True, capture_output=True)
            self.assertEqual(archive.read_bytes(), (second / archive.name).read_bytes())
            for name, contents in (("README.md", b"stale"), ("VERSION", b"1.3.0\r\n")):
                member = extract / "UniToolKit" / name
                original = member.read_bytes()
                member.write_bytes(contents)
                run = subprocess.run(
                    [sys.executable, "-B", "-m", "unitoolkit", "release", "--out", str(dist / "stale")],
                    cwd=extract / "UniToolKit", capture_output=True,
                )
                self.assertEqual(run.returncode, 1, name)
                self.assertFalse((dist / "stale").exists())
                member.write_bytes(original)


    def test_release_and_candidate_commands_use_separate_version_defaults(self):
        parser = cli.build_parser()
        verify = parser.parse_args(["verify-release", "tool.zip", "--expected-sha256", "00" * 32])
        self.assertEqual(verify.version, "1.3.0")
        preflight = parser.parse_args(["verify-candidate", "--candidate", "unused", "--expected-sha256", "00" * 32])
        self.assertEqual(preflight.version, "0.17.1")
        for kind in ("ota", "full", "all"):
            args = ["pack", kind, "--candidate", "unused", "--out-dir" if kind == "all" else "--out", "unused"]
            if kind != "ota":
                args.extend(["--inputs", "unused"])
            self.assertEqual(parser.parse_args(args).pack_version, "0.17.1")

    def test_default_release_version(self):
        self.assertEqual(__version__, "1.3.0")
        self.assertEqual(DEFAULT_PACKAGE_VERSION, "0.17.1")
        self.assertEqual(__version__, (HERE / "VERSION").read_text().strip())
        if (REPO / "y700_peripherals/y700_release.py").is_file():
            self.assertEqual(PROJECT_SOURCE_VERSION, (REPO / "VERSION").read_text().strip())
            self.assertEqual(DEFAULT_PACKAGE_VERSION, (REPO / "CANDIDATE_VERSION").read_text().strip())
        with tempfile.TemporaryDirectory() as folder:
            result = release.build_release(Path(folder) / "dist", log=None)
            self.assertEqual(result["version"], __version__)
            with zipfile.ZipFile(result["archive"]) as z:
                self.assertEqual(z.read("UniToolKit/VERSION").decode().strip(), __version__)

    def test_release_requires_notices(self):
        with tempfile.TemporaryDirectory() as folder:
            root = Path(folder)
            with self.assertRaises(release.ReleaseError):
                release.build_release(root / "dist", repo_root=root, log=None)
            self.assertFalse((root / "dist").exists())
            with zipfile.ZipFile(release.build_release(root / "ok", log=None)["archive"]) as archive:
                archive.extractall(root)
            toolkit = root / "UniToolKit"
            with mock.patch.object(release, "__file__", str(toolkit / "unitoolkit/release.py")):
                for name in ("NOTICE", "LICENSES/LicenseRef-MITNC-1.1.txt", "unitoolkit/cli.py"):
                    source = toolkit / name
                    original = source.read_bytes()
                    source.unlink()
                    with self.subTest(name=name), self.assertRaises(release.ReleaseError):
                        release.build_release(root / "dist", log=None)
                    self.assertFalse((root / "dist").exists())
                    source.write_bytes(original)

    def test_help(self):
        run = subprocess.run(
            [sys.executable, "-B", "-m", "unitoolkit", "--help"],
            cwd=HERE,
            capture_output=True,
            text=True,
        )
        self.assertEqual(run.returncode, 0, run.stderr)
        self.assertIn("sensors", run.stdout)
        self.assertIn("pack", run.stdout)


class CandidateStatusTests(unittest.TestCase):
    def _run(self, *args):
        return subprocess.run([sys.executable, "-B", "-m", "unitoolkit", "candidate-status",
                               *args], cwd=HERE, capture_output=True, text=True,
                              encoding="utf-8")

    def _good(self):
        row = dict(status="PASS", exit=0, sanitizer_lines=0, seconds=1.25)
        return {**{name: row.copy() for name in ("panel", "dp", "cursor", "color", "bands", "blank-wake")},
                "panel-frame-personalities": dict(status="BLOCKED",
                    reason="requires legitimate Apple SDK and framework runtime; no substitute")}

    def test_default_and_experimental_status(self):
        default = self._run("--json")
        self.assertEqual(default.returncode, 0, default.stderr)
        candidate = json.loads(default.stdout)
        self.assertEqual(candidate["toolkit_version"], "1.3.0")
        self.assertEqual(candidate["default_source_version"], "1.3.0")
        self.assertEqual(candidate["default_source_graphics"], "TM130")
        self.assertEqual(candidate["default_package_version"], "0.17.1")
        self.assertEqual(candidate["default_package_graphics"], "TurnipMetal 03")
        self.assertEqual(candidate["selected_source_version"], "1.3.0")
        self.assertEqual(candidate["selected_source_graphics"], "TM130")
        self.assertEqual(candidate["candidate_kind"], "partial-experimental-source")
        self.assertIs(candidate["installable_package"], False)
        self.assertIs(candidate["accepts_display_report"], False)
        explicit = self._run("--version", "1.3.0", "--json")
        self.assertEqual(explicit.returncode, 0, explicit.stderr)
        self.assertEqual(candidate, json.loads(explicit.stdout))
        historical = self._run("--version", "1.0.1", "--json")
        self.assertEqual(historical.returncode, 0, historical.stderr)
        h = json.loads(historical.stdout)
        self.assertEqual((h["selected_source_version"], h["selected_source_graphics"], h["candidate_kind"]),
                         ("1.0.1", "TM100", "experimental-source"))
        legacy = self._run("--version", "0.17.1", "--json")
        self.assertEqual(legacy.returncode, 0, legacy.stderr)
        stable = json.loads(legacy.stdout)
        self.assertEqual(stable["default_source_version"], "1.3.0")
        self.assertEqual(stable["default_package_version"], "0.17.1")
        self.assertEqual(stable["selected_source_version"], "0.17.1")
        self.assertEqual(stable["default_graphics"], "TurnipMetal 03")  # existing package alias
        self.assertEqual(stable["selected_source_graphics"], "TurnipMetal 03")
        self.assertEqual(stable["candidate_kind"], "default-package-preflight")
        self.assertIsNone(candidate["display_report"])
        self.assertFalse(candidate["target_runtime_validated"])
        self.assertFalse(candidate["installation_validated"])
        self.assertFalse(stable["target_runtime_validated"])
        self.assertFalse(stable["installation_validated"])
        self.assertNotEqual(self._run("--version", "1.0.2").returncode, 0)

    def test_tm110_partial_source_is_opt_in(self):
        result = self._run("--version", "1.1.0", "--json")
        self.assertEqual(result.returncode, 0, result.stderr)
        selected = json.loads(result.stdout)
        self.assertEqual((selected["selected_source_version"], selected["selected_source_graphics"],
                          selected["candidate_kind"], selected["integration_status"]),
                         ("1.1.0", "TM110", "partial-experimental-source", "partial"))
        self.assertEqual((selected["default_source_version"], selected["default_source_graphics"],
                          selected["default_package_version"], selected["default_graphics"]),
                         ("1.3.0", "TM130", "0.17.1", "TurnipMetal 03"))
        for field in ("accepts_display_report", "installable_package",
                      "target_runtime_validated", "installation_validated"):
            self.assertIs(selected[field], False, field)
        self.assertIsNone(selected["display_report"])
        text = self._run("--version", "1.1.0")
        self.assertEqual(text.returncode, 0, text.stderr)
        self.assertIn("仅部分适配", text.stdout)
        self.assertIn("不是可安装包", text.stdout)
        for version in (["--version", "1.0.0"], ["--version", "1.0.1"], ["--version", "0.17.1"]):
            previous = self._run(*version, "--json")
            self.assertEqual(previous.returncode, 0, previous.stderr)
            self.assertNotIn("integration_status", json.loads(previous.stdout))

    def test_tm120_remains_explicit_not_default(self):
        r=self._run("--version","1.2.0","--json")
        self.assertEqual(r.returncode,0,r.stderr)
        data=json.loads(r.stdout)
        self.assertEqual((data["selected_source_graphics"], data["default_source_graphics"],
                          data["default_package_version"]), ("TM120","TM130","0.17.1"))
        self.assertIs(data["installable_package"],False)

    def test_tm130_partial_candidate_has_no_install_or_runtime_proof(self):
        r=self._run("--version","1.3.0","--json")
        self.assertEqual(r.returncode,0,r.stderr)
        x=json.loads(r.stdout)
        self.assertEqual((x["selected_source_graphics"],x["default_source_version"],x["default_package_version"]),("TM130","1.3.0","0.17.1"))
        for name in ("accepts_display_report","installable_package","installation_validated","target_runtime_validated"):
            self.assertIs(x[name],False)
        self.assertIn("不是可安装包",self._run("--version","1.3.0").stdout)

    def test_tm110_rejects_even_valid_tm100_evidence(self):
        with tempfile.TemporaryDirectory() as directory:
            path = Path(directory) / "display-verification.json"
            raw = json.dumps(self._good()).encode()
            path.write_bytes(raw)
            args = ("--display-report", str(path), "--expected-sha256", sha256(raw), "--json")
            self.assertEqual(self._run("--version", "1.0.1", *args).returncode, 0)
            for source in (("--version", "1.1.0"), ("--version", "1.2.0"), ("--version", "1.3.0"), ()):
                result = self._run(*source, *args)
                self.assertEqual(result.returncode, 1, result.stderr)
                self.assertIn("仅识别实验性 TM100", result.stderr)
                self.assertEqual(result.stdout, "")
                self.assertEqual(path.read_bytes(), raw)
                self.assertEqual(list(Path(directory).iterdir()), [path])

    def test_display_report_and_read_only(self):
        with tempfile.TemporaryDirectory() as directory:
            path = Path(directory) / "display-verification.json"
            report = self._good()
            for expected in ("HOST_PASS_WITH_BLOCKED", "HOST_PASS"):
                raw = json.dumps(report).encode()
                path.write_bytes(raw)
                args = ("--version", "1.0.1", "--display-report", str(path),
                        "--expected-sha256", sha256(raw))
                response = self._run(*args, "--json")
                self.assertEqual(response.returncode, 0, response.stderr)
                result = json.loads(response.stdout)
                self.assertEqual(result["display_report"]["status"], expected)
                self.assertEqual(result["display_report"]["sha256"], sha256(raw))
                self.assertFalse(result["installation_validated"])
                self.assertFalse(result["target_runtime_validated"])
                self.assertEqual(path.read_bytes(), raw)
                self.assertEqual(list(Path(directory).iterdir()), [path])
                self.assertIn(expected, self._run(*args).stdout)
                implicit = self._run(*args[2:], "--json")
                self.assertEqual(implicit.returncode, 1, implicit.stderr)
                self.assertIn("仅识别实验性 TM100", implicit.stderr)
                self.assertEqual(implicit.stdout, "")
                report["panel-frame-personalities"] = report["panel"].copy()

    def test_display_versions_are_not_interchangeable(self):
        with tempfile.TemporaryDirectory() as folder:
            path = Path(folder) / "display.json"
            report = self._good()
            for recorded, other in (("1.0.1", "1.0.0"), ("1.0.0", "1.0.1")):
                if recorded == "1.0.0":
                    del report["blank-wake"]
                raw = json.dumps(report).encode()
                path.write_bytes(raw)
                args = ("--display-report", str(path), "--expected-sha256", sha256(raw), "--json")
                result = self._run("--version", recorded, *args)
                self.assertEqual(result.returncode, 0, result.stderr)
                self.assertEqual(json.loads(result.stdout)["selected_source_version"], recorded)
                self.assertNotEqual(self._run("--version", other, *args).returncode, 0)
                self.assertEqual(path.read_bytes(), raw)

    def test_invalid_reports_stop(self):
        reports = []
        for lane in ("dp", "blank-wake", "panel-frame-personalities"):
            row = self._good()
            del row[lane]
            reports.append(row)
        row = self._good()
        row["unknown"] = row["panel"]
        reports.append(row)
        for field, invalid in (("status", "FAIL"), ("status", "BLOCKED"), ("exit", 1),
                               ("exit", False), ("sanitizer_lines", 1), ("seconds", -1),
                               ("seconds", True), ("seconds", float("nan")),
                               ("seconds", float("inf")), ("seconds", 10**400),
                               ("other", 1)):
            row = self._good()
            row["dp"][field] = invalid
            reports.append(row)
        row = self._good()
        row["panel-frame-personalities"]["reason"] = "unknown"
        reports.append(row)
        encoded = [json.dumps(row).encode() for row in reports]
        encoded += [b"{bad", b"[]", b'{"panel":1,"panel":2}', b" " * 65537,
                    b"[" * 1500 + b"]" * 1500]
        with tempfile.TemporaryDirectory() as directory:
            path = Path(directory) / "report.json"
            for raw in encoded:
                with self.subTest(report=raw[:100]):
                    path.write_bytes(raw)
                    result = self._run("--version", "1.0.1", "--display-report", str(path),
                                       "--expected-sha256", sha256(raw), "--json")
                    self.assertEqual(result.returncode, 1, result.stderr)
                    self.assertIn("STOP:", result.stderr)
                    self.assertFalse(result.stdout)
            path.write_bytes(json.dumps(self._good()).encode())
            digest = sha256(path.read_bytes())
            for args in (("--version", "1.0.1", "--display-report", str(path)),
                         ("--version", "1.0.1", "--expected-sha256", digest),
                         ("--version", "0.17.1", "--display-report", str(path), "--expected-sha256", digest),
                         ("--version", "1.0.1", "--display-report", str(path),
                          "--expected-sha256", "0" * 64),
                         ("--version", "1.0.1", "--display-report", str(path),
                          "--expected-sha256", "invalid"),
                         ("--version", "1.0.1", "--display-report", str(path) + ".missing",
                          "--expected-sha256", digest)):
                result = self._run(*args)
                self.assertEqual(result.returncode, 1, result.stderr)
                self.assertIn("STOP:", result.stderr)
                self.assertFalse(result.stdout)


if __name__ == "__main__":
    unittest.main(verbosity=2)
