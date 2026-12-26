#!/usr/bin/env python3
# SPDX-License-Identifier: LicenseRef-MITNC-1.1
# Rights-Reserved: TDM reserved under EU 2019/790 Art. 4(3), subject to LICENSE
"""Offline host tests for UniToolKit. No device, network, root or 7-Zip required."""
from __future__ import annotations

import hashlib
import importlib.util
import json
import os
from pathlib import Path
import shutil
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

from unitoolkit import __version__  # noqa: E402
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


class SensorPackTests(unittest.TestCase):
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
        code = cli.main(["sensors", "--out", str(out), "--via", "edl",
                         "--programmer", str(programmer)])
        self.assertEqual(code, 1)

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
        self.boot = make_boot_bin()
        (darwin / "BOOT.BIN").write_bytes(self.boot)
        (darwin / "erhai-sensors.pack").write_bytes(self.pack)
        (self.candidate / "boot-args.txt").write_text("ys=1 sm8750-gpu=2\n")
        (self.candidate / "SHA256SUMS").write_text(
            f"{sha256(self.boot)}  EFI/DARWIN/BOOT.BIN\n"
            f"{sha256(self.pack)}  EFI/DARWIN/erhai-sensors.pack\n"
        )

    def _make_inputs(self) -> Path:
        inputs = self.root / "inputs.zip"
        payload = {
            "shared/EFI/DARWIN/BOOT.BIN": self.boot,
            "system/header.bin": b"H" * 128,
        }
        manifest = {
            "model": "TB322FC",
            "kind": "stock-install-inputs",
            "directly_flashable": False,
            "requires_unlocked_bl": True,
            "system_logical_bytes": 208718004224,
            "sha256": {name: sha256(data) for name, data in payload.items()},
        }
        with zipfile.ZipFile(inputs, "x", zipfile.ZIP_DEFLATED) as archive:
            archive.writestr("manifest.json", json.dumps(manifest))
            for name, data in payload.items():
                archive.writestr(name, data)
        return inputs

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
        out = self.root / "full-missing.zip"
        previous = os.getcwd()
        os.chdir(self.root)
        try:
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
        with self.assertRaises(packaging.PackageError):
            packaging.load_candidate(bad)
        mismatch = self.root / "mismatch"
        shutil.copytree(self.candidate, mismatch)
        (mismatch / "EFI/DARWIN/erhai-sensors.pack").write_bytes(self.pack[:-1] + b"\1")
        with self.assertRaises(packaging.PackageError):
            packaging.load_candidate(mismatch)

    def test_existing_output_is_refused(self):
        out = self.root / "exists.zip"
        out.write_bytes(b"keep")
        code = cli.main(["pack", "ota", "--candidate", str(self.candidate), "--out", str(out)])
        self.assertEqual(code, 1)
        self.assertEqual(out.read_bytes(), b"keep")


class ReleaseTests(unittest.TestCase):
    def test_release_archive(self):
        with tempfile.TemporaryDirectory() as folder:
            dist = Path(folder) / "dist"
            result = release.build_release(dist, "v0.15.0-test", tag="v0.15.0-test", log=None)
            archive = Path(result["archive"])
            self.assertTrue(archive.is_file())
            self.assertEqual(archive.name, "UniToolKit-v0.15.0-test.zip")
            self.assertTrue((dist / (archive.name + ".sha256")).is_file())
            self.assertTrue((dist / "SHA256SUMS").is_file())
            self.assertTrue((dist / "RELEASE_NOTES.md").is_file())
            recorded = (dist / "SHA256SUMS").read_text().splitlines()
            self.assertEqual(recorded[0], f"{sha256(archive.read_bytes())}  {archive.name}")
            with zipfile.ZipFile(archive) as z:
                names = z.namelist()
                self.assertIn("UniToolKit/unitoolkit/cli.py", names)
                self.assertIn("UniToolKit/README.md", names)
                self.assertIn("UniToolKit/VERSION", names)
                self.assertIn("UniToolKit/SHA256SUMS", names)
                self.assertIn("UniToolKit/LICENSES/LicenseRef-MITNC-1.1.txt", names)
                self.assertIn("SHA256SUMS", names)
                self.assertEqual(z.read("UniToolKit/VERSION"), b"v0.15.0-test\n")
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
            self.assertIn("UniToolKit v0.15.0-test", run.stdout)
            # Repack outside a checkout. The new zip must contain the very
            # same license, NOTICE and checksums, even without a parent repo.
            second = Path(folder) / "second"
            subprocess.run([sys.executable, "-B", "-m", "unitoolkit", "release", "--out", str(second)],
                           cwd=extract / "UniToolKit", check=True, capture_output=True)
            self.assertEqual(archive.read_bytes(), (second / archive.name).read_bytes())

    def test_default_release_version(self):
        self.assertEqual(__version__, (HERE / "VERSION").read_text().strip())
        if (REPO / "y700_peripherals/y700_release.py").is_file():
            self.assertEqual(__version__, (REPO / "VERSION").read_text().strip())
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


if __name__ == "__main__":
    unittest.main(verbosity=2)
