#!/usr/bin/env python3
# SPDX-License-Identifier: BSD-2-Clause-Patent
"""Read only sensors/registry from a local ext4 persist snapshot. Never mount it."""
import struct
import argparse
import importlib.util
import os
from pathlib import Path

PACK_SOURCE = (Path(__file__).resolve().parents[1] /
               'y700-macos/drivers/soc/sensors/make-erhai-sensor-pack.py')
spec = importlib.util.spec_from_file_location('sensor_pack', PACK_SOURCE)
sensor_pack = importlib.util.module_from_spec(spec)
spec.loader.exec_module(sensor_pack)

SOC = dict(hw_platform='QRD', platform_subtype='Unknown', platform_subtype_id='0',
           platform_version='131072', soc_id='618', revision='2.0')
PREFIX = '/mnt/vendor/persist/sensors/registry/'


def require(ok):
    if not ok:
        raise ValueError('Unsupported or incomplete sensor registry')


def u16(b, pos):
    return struct.unpack_from('<H', b, pos)[0]


def u32(b, pos):
    return struct.unpack_from('<I', b, pos)[0]


class Persist:
    def __init__(self, data):
        self.data = data
        sb = data[1024:2048]
        require(u16(sb, 56) == 0xef53 and u32(sb, 24) <= 2)
        self.bs = 1024 << u32(sb, 24)
        self.group = u32(sb, 40)
        self.inode = u16(sb, 88)
        self.desc = max(u16(sb, 254), 32)
        require(self.group and 128 <= self.inode <= self.bs and self.desc in (32, 64))

    def read(self, num, directory):
        require(0 < num <= len(self.data) // 128)
        group, index = divmod(num - 1, self.group)
        descriptor = max(2048, self.bs) + group * self.desc
        base = u32(self.data, descriptor + 8) * self.bs + index * self.inode
        node = self.data[base:base + self.inode]
        require(u16(node, 0) >> 12 == (4 if directory else 8))
        size = u32(node, 4)
        require(size <= 1 << 20 and u32(node, 108) == 0)
        if size == 0:
            return b''
        require(u32(node, 32) & 0x80000)
        output = bytearray(size)
        visited = set()

        def walk(extents, depth):
            n = u16(extents, 2)
            require(u16(extents, 0) == 0xf30a and u16(extents, 6) == depth and
                    0 <= depth <= 3 and (n + 1) * 12 <= len(extents))
            for i in range(1, n + 1):
                pos = 12 * i
                if depth:
                    block = u32(extents, pos + 4)
                    require(block not in visited and len(visited) < 128 and not u16(extents, pos + 8))
                    visited.add(block)
                    walk(self.data[block*self.bs:(block+1)*self.bs], depth - 1)
                else:
                    number, count, hi, start = struct.unpack_from('<IHHI', extents, pos)
                    require(not hi and count and (start + count) * self.bs <= len(self.data))
                    off = number * self.bs
                    amount = min(count * self.bs, size - off)
                    require(amount > 0)
                    output[off:off+amount] = self.data[start*self.bs:start*self.bs+amount]
        walk(node[40:100], u16(node, 46))
        return bytes(output)

    def entries(self, inode):
        buf = self.read(inode, True)
        items = {}
        pos = 0
        while pos < len(buf):
            ino, width, length, kind = struct.unpack_from('<IHBB', buf, pos)
            require(width >= 8 + length and width % 4 == 0 and pos + width <= len(buf))
            if ino and kind in (1, 2):
                name = buf[pos+8:pos+8+length].decode('utf-8')
                require(name and '/' not in name and '\0' not in name)
                if name not in ('.', '..'):
                    items[name] = (ino, kind)
            pos += width
        return items

    def registry(self):
        base = self.entries(self.entries(self.entries(2)['sensors'][0])['registry'][0])
        items = self.entries(base['registry'][0])
        files = {}
        for name in ('sns_reg_version', 'parsed_file_list.csv', 'file1', 'file2'):
            if name in base and base[name][1] == 1:
                files[PREFIX+name] = self.read(base[name][0], False)
        size = sum(map(len, files.values()))
        for name, (ino, kind) in items.items():
            if kind == 1:
                body = self.read(ino, False)
                size += len(body)
                require(size < sensor_pack.MAX_PACK)
                files[PREFIX+'registry/'+name] = body
        require(len(files) > 50)
        return files


def build(vendor, persist):
    """Use only vendor sensor config, soc0 and the target tablet's own registry."""
    if not 0 < persist.stat().st_size <= 128 << 20:
        raise ValueError('Expected an ext4 persist backup of at most 128 MiB')
    files = Persist(persist.read_bytes()).registry()
    files.update({'/sys/devices/soc0/' + k: (v + '\n').encode() for k, v in SOC.items()})
    for path in [vendor / 'sns_reg_config', *sorted((vendor / 'config').rglob('*'))]:
        if path.is_symlink() or not path.is_file():
            continue
        if not path.resolve().is_relative_to(vendor.resolve()):
            raise ValueError('Sensor input outside vendor directory')
        files['/vendor/etc/sensors/' + path.relative_to(vendor).as_posix()] = path.read_bytes()
    for name in ('sns_reg_config', 'config/json.lst'):
        if '/vendor/etc/sensors/' + name not in files:
            raise ValueError('Missing vendor sensor input: ' + name)
    blob = sensor_pack.pack(files)
    require(len(blob) <= sensor_pack.MAX_PACK)
    return blob


def main():
    parser = argparse.ArgumentParser(description='Build a private TB322FU SSCPACK1 sensor file')
    parser.add_argument('--vendor', required=True, type=Path, help='extracted vendor/etc/sensors')
    parser.add_argument('--persist', required=True, type=Path, help='this tablet’s ext4 persist backup')
    parser.add_argument('--out', required=True, type=Path, help='new private erhai-sensors.pack')
    args = parser.parse_args()
    try:
        data = build(args.vendor, args.persist)
        args.out.parent.mkdir(parents=True, exist_ok=True)
        fd = os.open(args.out, os.O_CREAT | os.O_EXCL | os.O_WRONLY | getattr(os, 'O_BINARY', 0), 0o600)
        with os.fdopen(fd, 'wb') as dest:
            dest.write(data)
    except (ValueError, KeyError, OSError, struct.error) as exc:
        parser.error(str(exc))
    print(f'Built {len(data)} bytes. Keep this file private and use only on the source tablet.')


if __name__ == '__main__':
    main()
