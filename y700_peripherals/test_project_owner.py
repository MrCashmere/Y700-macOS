#!/usr/bin/env python3
# SPDX-License-Identifier: LicenseRef-MITNC-1.0
"""Offline test with the pre-normalization F1.1 Project image as the sole argument."""
from pathlib import Path
from hashlib import file_digest
import os
import subprocess
import sys
import tempfile
import project_owner as p


def digest(path):
    with path.open('rb') as f:
        return file_digest(f, 'sha256').hexdigest()


def files(path):
    # 7zz decodes every file, independent of the APFS object walker.
    with subprocess.Popen([p.SEVEN, 'x', '-so', path], stdout=subprocess.PIPE) as proc:
        result = file_digest(proc.stdout, 'sha256').hexdigest()
        assert proc.wait() == 0
    return result


def reject(msg, fn, *args):
    try:
        fn(*args)
    except (ValueError, SystemExit) as e:
        assert msg in str(e), e
        return
    raise AssertionError('unexpected acceptance: ' + msg)


def test(source, root):
    original = digest(source)
    out = root / 'Project-fixed.img'
    assert p.normalize(source, out) == out
    assert digest(source) == original and not out.samefile(source)
    offsets = p.verify(out)
    assert offsets.keys() == p.TARGETS and len(offsets) == 13
    assert files(out) == files(source)
    before, after = p.listing(source), p.listing(out)
    assert before.keys() == after.keys()
    for name, record in before.items():
        if name in p.TARGETS:
            assert record['User ID'] == record['Group ID'] == '99'
            assert dict(record, **{'User ID': '0', 'Group ID': '0'}) == after[name]
        else:
            assert record == after[name]
    print('PASS 7zz decoded file hash, all', len(before), 'metadata entries and 13 target paths')
    reject('already exists', p.normalize, source, out)
    reject('unexpected metadata', p.normalize, out, root / 'rerun.img')
    assert not (root / 'rerun.img').exists()
    link = root / 'alias.img'
    link.symlink_to(out)
    reject('standalone regular', p.normalize, link, root / 'alias-result.img')
    assert not (root / 'alias-result.img').exists()
    print('PASS immutable input, refuse overwrite, second pass, symlink')

    data = bytearray(p.snapshot(out))
    a = p.apfs_tools()
    blocks = {at // p.PAGE * p.PAGE for at in offsets.values()}
    for start in blocks:
        assert data[start:start + 8] == a.grow.fletcher64(data[start + 8:start + p.PAGE])
    at = offsets[p.PLIST]
    start = at // p.PAGE * p.PAGE
    pristine = data[start:start + p.PAGE]
    data[start] ^= 1
    reject('checksum mismatch', p.locate, a, data, after, 0)
    data[start:start + p.PAGE] = pristine
    # These failures have valid checksums. Reject an owner mismatch, mode drift
    # and a valid inode with a name inconsistent with the directory entry.
    wrong_name = data.index(b'local.y700.perf.plist\0', at, at + 96)
    for index, reason in ((at, 'inode mode'), (at + 8, 'inode mode'), (wrong_name, 'inode/path')):
        data[index] ^= 1
        data[start:start + 8] = a.grow.fletcher64(data[start + 8:start + p.PAGE])
        reject(reason, p.locate, a, data, after, 0)
        data[start:start + p.PAGE] = pristine
    wrong = dict(after)
    wrong[p.PERF] = dict(after[p.PERF], iNode=after[p.PLIST]['iNode'])
    reject('inode/path', p.locate, a, data, wrong, 0)
    print('PASS malformed checksum, wrong uid/mode/name and ambiguous inode rejected')

    for offset in offsets.values():
        assert data[offset:offset + 8] == bytes(8)
        data[offset:offset + 8] = (99).to_bytes(4, 'little') * 2
    for start in blocks:
        data[start:start + 8] = a.grow.fletcher64(data[start + 8:start + p.PAGE])
    assert data == p.snapshot(source) and digest(source) == original
    print('PASS independent byte-for-byte reconstruction of the original image', original)


if __name__ == '__main__':
    if not __debug__ or len(sys.argv) != 2:
        raise SystemExit('python3 -B test_project_owner.py /absolute/path/to/pre-normalization.img')
    os.umask(0o077)
    with tempfile.TemporaryDirectory(prefix='y700-owner-test-', dir='/private/tmp') as d:
        test(Path(sys.argv[1]), Path(d))
