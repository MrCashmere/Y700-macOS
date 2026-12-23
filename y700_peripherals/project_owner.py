# SPDX-License-Identifier: LicenseRef-MITNC-1.0
"""Set ownership on the new F1.1 payload in a detached, disposable Project image.

Use the existing APFS tools for checkpoint / volume / filesystem traversal. Only
an unsealed, single-volume, snapshot-free Project image is accepted. No mount,
host chown, block-device access or in-place changes to the source image.
"""
from pathlib import Path
from types import SimpleNamespace
import hashlib
import os
import runpy
import stat
import struct
import subprocess
import sys
import tempfile

HERE = Path(__file__).resolve().parent
IMAGE = HERE.parent / 'y700-macos/image'
SEVEN = HERE.parents[1] / 'bin/7zz'
SIZE = 106954752
PAGE = 4096
PERF = 'opt/erhai/libexec/y700-perf'
PLIST = 'System/Library/LaunchDaemons/local.y700.perf.plist'
G7 = 'opt/erhai/libexec/y700-g7'
BUNDLE = G7 + '/NativeAdrenoMetal.bundle/Contents/'
MODES = {PERF: 0o100755, PLIST: 0o100644, G7 + '/NativeAdrenoMetal.publish': 0o100644,
         BUNDLE + 'Info.plist': 0o100644, BUNDLE + '_CodeSignature/CodeResources': 0o100644,
         BUNDLE + 'MacOS/NativeAdrenoMetal': 0o100755, BUNDLE + 'Resources/gpu-build.json': 0o100644}
DIRS = {str(p) for name in MODES for p in Path(name).parents if p != Path('.')}
TARGETS = set(MODES) | {d for d in DIRS if d == G7 or d.startswith(G7 + '/')}
MODES.update(dict.fromkeys(DIRS, 0o40755))
TEXT_MODE = {0o100644: '-rw-r--r--', 0o100755: '-rwxr-xr-x', 0o40755: 'drwxr-xr-x'}


def require(ok, why):
    if not ok:
        raise ValueError('Project image: ' + why)


def apfs_tools():
    # Use the unmodified GPL tools from y700-macos/image/apfs-tools/scripts.
    old = sys.path[:]
    try:
        sys.path.insert(0, str(IMAGE))
        return SimpleNamespace(**runpy.run_path(str(IMAGE / 'apfs-tools/scripts/apfs-add-volumes.py')))
    finally:
        sys.path[:] = old


def listing(path):
    run = subprocess.run(['/sbin/fsck_apfs', '-n', path], stdout=subprocess.PIPE,
                         stderr=subprocess.STDOUT, timeout=120)
    require(run.returncode == 0, 'fsck_apfs failed: ' + run.stdout[-800:].decode(errors='replace'))
    text = subprocess.check_output([SEVEN, 'l', '-slt', '-ba', path], text=True, timeout=60)
    result = {}
    seen = set()
    for item in text.strip('\n').split('\n\n'):
        fields = {}
        for line in item.splitlines():
            key, sep, value = line.partition(' = ')
            require(sep and key not in fields, 'ambiguous 7zz entry')
            fields[key] = value
        name = fields['Path']
        inode = int(fields['iNode'])
        require(name not in result and inode not in seen and not fields['Symbolic Link']
                and fields['Alternate Stream'] == '-', 'duplicate or linked entry')
        seen.add(inode)
        result[name] = fields
    require({n for n in result if n == G7 or n.startswith(G7 + '/')} == TARGETS - {PERF, PLIST},
            'unexpected G7 layout')
    require(MODES.keys() <= result.keys(), 'missing path')
    return result


def filesystem(a, data):
    require(len(data) == SIZE and data[32:36] == b'NXSB' and struct.unpack_from('<IQ', data, 36)
            == (PAGE, SIZE // PAGE), 'wrong container geometry')
    source = a.Blocks(SimpleNamespace(map=data))
    tx = a.Transaction(source)
    require(tx.sb[8:984] == data[8:984] and tx.sb[992:] == data[992:PAGE],
            'stale checkpoint')  # nx_counters may differ in the block-zero copy
    (slot, oid, block, sb), = tx.volumes()
    require(slot == 0 and sb[32:40] == b'APSB\0\0\0\0' and a.u64(sb, 8) == oid
            and a.u64(sb, 16) == tx.old_xid, 'unexpected volume checkpoint')
    vol = a.Volume(source, block, sb, files=True)
    require(vol.name == 'Project' and vol.max_xid() == tx.old_xid and sb[964:966] == b'\0\0',
            'wrong volume')
    meta = set(vol.metadata() + [block])
    require(len(meta) == len(vol.metadata()) + 1 and all(0 < p < SIZE // PAGE for p in meta),
            'aliased metadata')
    require(all(not (start <= p < start + length) for start, length in vol.extents for p in meta),
            'metadata overlaps file data')
    require(len(vol.fs_nodes) == len(vol.objects)
            and {n.name: (a.u64(n.data, 16), n.block) for n in vol.fs_nodes} == vol.objects,
            'inconsistent filesystem object map')
    return vol.fs_nodes


def xname(record):
    # j_inode_val_t.xfields: xfield_blob_t, descriptors, then 8-byte-aligned values.
    count, used = struct.unpack_from('<HH', record, 92)
    at = 96 + count * 4
    require(at + used == len(record), 'bad inode extended fields')
    names = []
    for i in range(count):
        tag, _, size = struct.unpack_from('<BBH', record, 96 + 4 * i)
        if tag == 4:  # INO_EXT_TYPE_NAME
            names.append(record[at:at + size])
        at += (size + 7) & ~7
    require(at == len(record) and len(names) == 1, 'missing or ambiguous inode name')
    return names[0]


def locate(a, data, entries, owner):
    """Pair 7zz path resolution with active APFS directory and inode records."""
    inodes, links = {}, {}
    for n in filesystem(a, data):
        if n.level:
            continue
        require(struct.unpack_from('<QQIIHH', n.data, 8) == (n.name, a.u64(n.data, 16), 3, 14, 2, 0),
                'unexpected filesystem leaf')
        spans = []
        keys = 56 + sum(struct.unpack_from('<HH', n.data, 40))
        for k, kl, v, vl in n.records:
            require(kl >= 8 and keys <= k < k + kl <= PAGE and keys <= v < v + vl <= PAGE,
                    'invalid record bounds')
            spans.extend(((k, k + kl), (v, v + vl)))
            key = a.u64(n.data, k)
            kind, oid = key >> 60, key & a.OBJ_ID_MASK
            if kind == 3:  # APFS_TYPE_INODE
                require(kl == 8 and vl >= 92 and oid not in inodes, 'ambiguous inode')
                inodes[oid] = n.block * PAGE + v, n.data[v:v + vl]
            elif kind == 9:  # j_drec_hashed_key_t and j_drec_val_t
                length = struct.unpack_from('<I', n.data, k + 8)[0] & 1023
                require(kl == 12 + length and length >= 2 and vl >= 18, 'bad directory record')
                child = a.u64(n.data, v)
                require(child not in links, 'multiple directory links')
                links[child] = oid, n.data[k + 12:k + kl], n.data[v + 16] & 15
        spans.sort()
        require(all(x[1] <= y[0] for x, y in zip(spans, spans[1:])), 'overlapping records')
    result = {}
    for name, mode in MODES.items():
        item = entries[name]
        oid = int(item['iNode'])
        parent = str(Path(name).parent)
        pid = int(entries[parent]['iNode']) if parent != '.' else 2
        raw = Path(name).name.encode() + b'\0'
        directory = stat.S_ISDIR(mode)
        pair = (owner, owner) if name in TARGETS else (0, 0)
        require((int(item['User ID']), int(item['Group ID'])) == pair and item['Mode'] == TEXT_MODE[mode]
                and item['Primary Name'] == Path(name).name and int(item['Parent iNode']) == pid
                and item['Links'] == ('' if directory else '1'), 'unexpected metadata for ' + name)
        at, rec = inodes[oid]
        require(links[oid] == (pid, raw, 4 if directory else 8) and xname(rec) == raw
                and struct.unpack_from('<QQ', rec) == (pid, oid), 'inode/path mismatch for ' + name)
        require(struct.unpack_from('<IIH', rec, 72) == (*pair, mode), 'inode mode or owner mismatch')
        if not directory:
            require(struct.unpack_from('<I', rec, 56)[0] == 1, 'hard link')
        if name in TARGETS:
            result[name] = at + 72
    require(len(set(result.values())) == len(TARGETS), 'ambiguous ownership offsets')
    return result


def snapshot(path):
    info = path.lstat()
    require(stat.S_ISREG(info.st_mode) and info.st_nlink == 1 and info.st_size == SIZE,
            'need a standalone regular Project image')
    with os.fdopen(os.open(path, os.O_RDONLY | os.O_NOFOLLOW), 'rb') as f:
        require(os.path.samestat(info, os.fstat(f.fileno())), 'image changed')
        data = f.read(SIZE + 1)
    require(len(data) == SIZE, 'wrong image size')
    return data


def verify(image):
    """Independently check a detached Project image after packing."""
    path = Path(image).resolve(strict=True)
    require(not Path(image).is_symlink(), 'image symlink')
    data = snapshot(path)
    return locate(apfs_tools(), data, listing(path), 0)


def normalize(source, destination):
    """Publish a validated new image exclusively. Never change or overwrite the input."""
    src, dst = Path(source), Path(destination)
    require(not dst.exists() and not dst.is_symlink(), 'destination already exists')
    require(dst.parent.stat().st_uid == os.getuid() and not dst.parent.stat().st_mode & 0o022,
            'need a private build directory')
    original = snapshot(src)
    a = apfs_tools()
    with tempfile.TemporaryDirectory(dir=dst.parent) as root:
        tmp = Path(root) / 'Project.img'
        tmp.write_bytes(original)
        entries = listing(tmp)
        offsets = locate(a, original, entries, 99)
        blocks = {at // PAGE * PAGE for at in offsets.values()}
        with tmp.open('r+b') as f:
            for start in blocks:
                page = bytearray(original[start:start + PAGE])
                for name, at in offsets.items():
                    if start <= at < start + PAGE:
                        struct.pack_into('<II', page, at - start, 0, 0)
                        entries[name].update({'User ID': '0', 'Group ID': '0'})
                a.seal(page)
                require(page[:8] == a.grow.fletcher64(page[8:]), 'checksum mismatch')
                f.seek(start)
                f.write(page)
            f.flush()
            os.fsync(f.fileno())
        after = listing(tmp)
        require(after == entries, 'unexpected 7zz listing change')
        data = bytearray(snapshot(tmp))
        require(locate(a, data, after, 0) == offsets, 'different inode locations')
        # Undo only the allowed fields in RAM. This includes a comparison of
        # every stream, data block, free block and old checkpoint to the input.
        for at in offsets.values():
            data[at:at + 8] = original[at:at + 8]
        for at in blocks:
            data[at:at + 8] = original[at:at + 8]
        require(data == original, 'unrelated bytes changed')
        with src.open('rb') as f:
            require(hashlib.file_digest(f, 'sha256').digest() == hashlib.sha256(original).digest(),
                    'source image changed')
        os.link(tmp, dst)
    print('Project APFS verified', len(offsets), 'root-owned entries in', len(blocks), 'leaf blocks')
    return dst
