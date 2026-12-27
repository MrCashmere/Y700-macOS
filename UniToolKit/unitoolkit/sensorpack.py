# SPDX-License-Identifier: LicenseRef-MITNC-1.1
# Rights-Reserved: TDM reserved under EU 2019/790 Art. 4(3), subject to LICENSE
"""SSCPACK1 sensor pack codec and read-only ext4 persist registry reader.

The SSCPACK1 layout matches ``y700-macos/drivers/soc/sensors/make-erhai-sensor-pack.py``
(BSD-2-Clause-Patent, Copyright (c) 2026, UniXNU contributors and Leo Zhang) and the
ext4 directory/inode subset matches ``y700_sdhc/make_y700_sensor_pack.py``
(BSD-2-Clause-Patent). Both files remain the authoritative generators in this
repository; this module keeps the release toolkit self-contained.
"""
from __future__ import annotations

import struct

MAX_ENTRIES = 8192
MAX_NAMES = 0x100000
MAX_PACK = 4 << 20
REGISTRY_PREFIX = "/mnt/vendor/persist/sensors/registry"
VENDOR_PREFIX = "/vendor/etc/sensors"
SOC_PREFIX = "/sys/devices/soc0"
SOC_ATTRS = (
    "hw_platform",
    "platform_subtype",
    "platform_subtype_id",
    "platform_version",
    "soc_id",
    "revision",
)
#: TB322FC (SM8750) /sys/devices/soc0 attributes used when only persist is readable.
TB322FC_SOC = {
    "hw_platform": "QRD",
    "platform_subtype": "Unknown",
    "platform_subtype_id": "0",
    "platform_version": "131072",
    "soc_id": "618",
    "revision": "2.0",
}
SUPPORTED_SOC_ID = "618"


class SensorPackError(ValueError):
    """Raised for malformed sensor packs, vendor trees or persist images."""


def pack(files: dict[str, bytes]) -> bytes:
    """Return the SSCPACK1 bytes for ``{absolute path: bytes}``; parents are listed."""
    from pathlib import PurePosixPath

    directories = {"/"}
    for path in files:
        if (not path.startswith("/") or "\0" in path
                or any(part in ("", ".", "..") for part in path[1:].split("/"))):
            raise SensorPackError("invalid sensor pack path: " + repr(path))
        directories.update(map(str, PurePosixPath(path).parents))
    clash = directories & set(files)
    if clash:
        raise SensorPackError("both a file and a directory: " + ", ".join(sorted(clash)))
    names = sorted(directories | set(files), key=lambda text: text.encode())
    if len(names) > MAX_ENTRIES:
        raise SensorPackError(f"{len(names)} entries, the kernel takes {MAX_ENTRIES}")
    area, offsets = b"", {}
    for name in names:
        encoded = name.encode()
        if len(encoded) >= 256:
            raise SensorPackError("path too long: " + name)
        offsets[name] = len(area)
        area += encoded + b"\0"
    if len(area) > MAX_NAMES:
        raise SensorPackError(f"{len(area)} bytes of names, the kernel takes {MAX_NAMES}")
    at = 32 + 24 * len(names) + len(area)
    table, data = b"", []
    for name in names:
        if name in directories:
            table += struct.pack("<QQII", 0, 0, offsets[name], 1)
        else:
            body = files[name]
            table += struct.pack("<QQII", at, len(body), offsets[name], 0)
            data.append(body)
            at += len(body)
    if at > MAX_PACK:
        raise SensorPackError("sensor pack exceeds the loader's 4 MiB limit")
    head = table + area
    header = b"SSCPACK1" + struct.pack(
        "<IIQII", len(names), len(area), at, sum(head) & 0xFFFFFFFF, 0
    )
    return header + head + b"".join(data)


def unpack(raw: bytes) -> dict[str, bytes]:
    """Parse and validate an SSCPACK1 pack; directories are omitted."""
    if len(raw) > MAX_PACK:
        raise SensorPackError("sensor pack exceeds the loader's 4 MiB limit")
    if len(raw) < 32:
        raise SensorPackError("sensor pack is truncated")
    magic, count, names_bytes, total, checksum, reserved = struct.unpack_from(
        "<8sIIQII", raw, 0
    )
    if magic != b"SSCPACK1":
        raise SensorPackError("not an SSCPACK1 sensor pack")
    if reserved:
        raise SensorPackError("unexpected reserved field")
    if total != len(raw):
        raise SensorPackError("sensor pack length mismatch")
    table_end = 32 + 24 * count
    names_end = table_end + names_bytes
    if not 0 < count <= MAX_ENTRIES or not 0 < names_bytes <= MAX_NAMES or names_end > len(raw):
        raise SensorPackError("sensor pack table out of range")
    if sum(raw[32:names_end]) & 0xFFFFFFFF != checksum:
        raise SensorPackError("sensor pack table checksum mismatch")
    names = raw[table_end:names_end]
    if names[-1] != 0:
        raise SensorPackError("unterminated sensor pack name area")
    # SensorsPack.c uses a single, strictly byte-sorted table for files and directories.
    previous = b""
    files: dict[str, bytes] = {}
    for index in range(count):
        offset, size, name_offset, is_dir = struct.unpack_from(
            "<QQII", raw, 32 + 24 * index
        )
        if name_offset >= names_bytes or names[name_offset] != ord("/"):
            raise SensorPackError("bad sensor pack name offset")
        end = names.find(b"\0", name_offset)
        encoded = names[name_offset:end]
        if encoded <= previous:
            raise SensorPackError("duplicate or unordered sensor pack path")
        previous = encoded
        try:
            name = encoded.decode()
        except UnicodeDecodeError as error:
            raise SensorPackError("invalid sensor pack name") from error
        if is_dir:
            if is_dir != 1 or offset or size:
                raise SensorPackError("invalid sensor pack directory entry: " + name)
            continue
        if offset < names_end or offset + size > len(raw):
            raise SensorPackError("sensor pack entry out of range: " + name)
        files[name] = raw[offset:offset + size]
    return files


def _u16(buffer: bytes, position: int) -> int:
    return struct.unpack_from("<H", buffer, position)[0]


def _u32(buffer: bytes, position: int) -> int:
    return struct.unpack_from("<I", buffer, position)[0]


class PersistImage:
    """Read-only ext4 persist snapshot. Never mounts the image."""

    def __init__(self, data: bytes):
        if len(data) < 2048:
            raise SensorPackError("persist image is truncated")
        self.data = data
        superblock = data[1024:2048]
        if _u16(superblock, 56) != 0xEF53:
            raise SensorPackError("persist image is not ext4")
        log_block = _u32(superblock, 24)
        if log_block > 2:
            raise SensorPackError("unsupported ext4 block size")
        self.block = 1024 << log_block
        self.group = _u32(superblock, 40)
        self.inode = _u16(superblock, 88)
        self.desc = max(_u16(superblock, 254), 32)
        if not self.group or not (128 <= self.inode <= self.block) or self.desc not in (32, 64):
            raise SensorPackError("unsupported ext4 layout")

    def read(self, number: int, directory: bool = False) -> bytes:
        if not 0 < number <= len(self.data) // 128:
            raise SensorPackError("ext4 inode number out of range")
        group, index = divmod(number - 1, self.group)
        descriptor = max(2048, self.block) + group * self.desc
        if descriptor + 12 > len(self.data):
            raise SensorPackError("ext4 group descriptor out of range")
        base = _u32(self.data, descriptor + 8) * self.block + index * self.inode
        if base + self.inode > len(self.data):
            raise SensorPackError("ext4 inode out of range")
        node = self.data[base:base + self.inode]
        if _u16(node, 0) >> 12 != (4 if directory else 8):
            raise SensorPackError("unexpected ext4 inode type")
        size = _u32(node, 4)
        if size > 1 << 20 or _u32(node, 108) != 0:
            raise SensorPackError("unsupported ext4 file size")
        if size == 0:
            return b""
        if not (_u32(node, 32) & 0x80000):
            raise SensorPackError("ext4 inode is not extent-based")
        output = bytearray(size)
        visited: set[int] = set()

        def walk(extents: bytes, depth: int) -> None:
            count = _u16(extents, 2)
            if not (
                _u16(extents, 0) == 0xF30A
                and _u16(extents, 6) == depth
                and 0 <= depth <= 3
                and (count + 1) * 12 <= len(extents)
            ):
                raise SensorPackError("unsupported ext4 extent tree")
            for i in range(1, count + 1):
                position = 12 * i
                if depth:
                    block = _u32(extents, position + 4)
                    if block in visited or len(visited) >= 128 or _u16(extents, position + 8):
                        raise SensorPackError("invalid ext4 extent index")
                    visited.add(block)
                    walk(
                        self.data[block * self.block:(block + 1) * self.block], depth - 1
                    )
                else:
                    logical, run, high, start = struct.unpack_from("<IHHI", extents, position)
                    if high or not run or (start + run) * self.block > len(self.data):
                        raise SensorPackError("invalid ext4 extent")
                    offset = logical * self.block
                    amount = min(run * self.block, size - offset)
                    if amount <= 0:
                        raise SensorPackError("invalid ext4 extent offset")
                    output[offset:offset + amount] = self.data[
                        start * self.block:start * self.block + amount
                    ]

        walk(node[40:100], _u16(node, 46))
        return bytes(output)

    def entries(self, inode: int) -> dict[str, tuple[int, int]]:
        buffer = self.read(inode, True)
        items: dict[str, tuple[int, int]] = {}
        position = 0
        while position < len(buffer):
            if position + 8 > len(buffer):
                raise SensorPackError("truncated ext4 directory entry")
            number, width, length, kind = struct.unpack_from("<IHBB", buffer, position)
            if not (width >= 8 + length and width % 4 == 0 and position + width <= len(buffer)):
                raise SensorPackError("invalid ext4 directory entry")
            if number and kind in (1, 2):
                try:
                    name = buffer[position + 8:position + 8 + length].decode("utf-8")
                except UnicodeDecodeError as error:
                    raise SensorPackError("invalid ext4 file name") from error
                if not name or "/" in name or "\0" in name:
                    raise SensorPackError("invalid ext4 file name")
                if name not in (".", ".."):
                    items[name] = (number, kind)
            position += width
        return items

    def registry(self) -> dict[str, bytes]:
        """Return registry paths relative to ``REGISTRY_PREFIX`` mapped to bytes."""
        root = self.entries(2)
        if "sensors" not in root:
            raise SensorPackError("persist image has no sensors directory")
        sensors_dir = self.entries(root["sensors"][0])
        if "registry" not in sensors_dir:
            raise SensorPackError("persist image has no sensors/registry directory")
        base = self.entries(sensors_dir["registry"][0])
        if "registry" not in base:
            raise SensorPackError("persist image has no sensors/registry/registry directory")
        items = self.entries(base["registry"][0])
        files: dict[str, bytes] = {}
        for name in ("sns_reg_version", "parsed_file_list.csv", "file1", "file2"):
            if name in base and base[name][1] == 1:
                files[name] = self.read(base[name][0], False)
        total = sum(map(len, files.values()))
        for name, (number, kind) in items.items():
            if kind == 1:
                body = self.read(number, False)
                total += len(body)
                if total >= MAX_PACK:
                    raise SensorPackError("sensor registry exceeds the 4 MiB pack limit")
                files["registry/" + name] = body
        if len(files) <= 50:
            raise SensorPackError(f"sensor registry has too few files: {len(files)}")
        return files


def registry_from_persist(data: bytes) -> dict[str, bytes]:
    """Parse an ext4 persist snapshot into registry-relative files."""
    return PersistImage(data).registry()


def _normalise_soc0(soc0: dict[str, str | bytes]) -> dict[str, str]:
    result: dict[str, str] = {}
    for name in SOC_ATTRS:
        if name not in soc0:
            raise SensorPackError("missing soc0 attribute: " + name)
        value = soc0[name]
        if isinstance(value, bytes):
            try:
                value = value.decode()
            except UnicodeDecodeError as error:
                raise SensorPackError("invalid soc0 attribute: " + name) from error
        value = value.strip()
        if not value:
            raise SensorPackError("empty soc0 attribute: " + name)
        result[name] = value
    if result["soc_id"] != SUPPORTED_SOC_ID:
        raise SensorPackError(
            f"unsupported SoC id {result['soc_id']!r}; UniToolKit targets TB322FC "
            f"(SM8750, soc_id {SUPPORTED_SOC_ID})"
        )
    return result


def build_pack(
    vendor: dict[str, bytes],
    registry: dict[str, bytes],
    soc0: dict[str, str | bytes],
) -> bytes:
    """Build the SSCPACK1 pack from vendor config, persist registry and soc0."""
    values = _normalise_soc0(soc0)
    files: dict[str, bytes] = {}
    for name, body in vendor.items():
        files[VENDOR_PREFIX + "/" + name] = bytes(body)
    for name, body in registry.items():
        files[REGISTRY_PREFIX + "/" + name] = bytes(body)
    for name, value in values.items():
        files[SOC_PREFIX + "/" + name] = (value + "\n").encode()
    for required in (
        VENDOR_PREFIX + "/sns_reg_config",
        VENDOR_PREFIX + "/config/json.lst",
    ):
        if required not in files:
            raise SensorPackError("missing vendor sensor input: " + required)
    registry_count = sum(1 for key in files if key.startswith(REGISTRY_PREFIX + "/"))
    if registry_count <= 50:
        raise SensorPackError(f"sensor registry has too few files: {registry_count}")
    blob = pack(files)
    if len(blob) > MAX_PACK:
        raise SensorPackError("sensor pack exceeds the loader's 4 MiB limit")
    if unpack(blob) != files:
        raise SensorPackError("sensor pack roundtrip mismatch")
    return blob
