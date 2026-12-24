# SPDX-License-Identifier: LicenseRef-MITNC-1.0
"""Export a local copy of the patched upstream sources and the integration diff against H."""
from pathlib import Path
import hashlib
import os
import tempfile
import zipfile
import driver as m

base = '3f359fa16c2b7eb0ffe97ef742739fb05185d8b7'
release = m.root/'release'
output = release/'Y700-Gen4-H-v0.14.8-Metal-OP1-Source.zip'


def export():
    if not __debug__:
        raise RuntimeError('requires assertions')
    os.umask(0o077)
    m.verify(m.src)
    assert not m.git(m.root, 'status', '--porcelain', '-uno')
    assert m.git(m.root, 'merge-base', base, 'HEAD').decode().strip() == base
    entries = {}
    for repo, prefix in ((m.root, 'y700_metal/'), (m.src, 'driver-source/')):
        for name in m.git(repo, 'ls-files', '-z', '--', '.').decode().split('\0'):
            if not name or (repo == m.src and (name == m.shader or name.endswith('.bin'))):
                continue
            path = repo/name
            assert path.is_file() and not path.is_symlink()
            assert path.resolve().is_relative_to(repo)
            entries[prefix+name] = (path.read_bytes(), os.access(path, os.X_OK))
    entries['H-to-OP1.patch'] = (m.git(m.root.parent, 'diff', '--binary', base, 'HEAD', '--',
                                       'README.md', 'NOTICE', 'y700_metal', 'y700_peripherals/project_owner.py'), False)
    entries['SHA256SUMS'] = (''.join(hashlib.sha256(data).hexdigest()+'  '+n+'\n'
        for n, (data, _) in sorted(entries.items())).encode(), False)
    release.mkdir(exist_ok=True)
    prefix = 'Y700-H-OP1/'
    with tempfile.TemporaryDirectory(dir=release) as tmp:
        target = Path(tmp)/output.name
        with zipfile.ZipFile(target, 'x') as z:
            for name, (data, exe) in sorted(entries.items()):
                info = zipfile.ZipInfo(prefix+name)
                info.external_attr = (0o100755 if exe else 0o100644) << 16
                info.compress_type = zipfile.ZIP_DEFLATED
                z.writestr(info, data)
        with zipfile.ZipFile(target) as z:
            assert z.testzip() is None and len(z.namelist()) == len(entries)
            assert all(z.read(prefix+n) == data for n, (data, _) in entries.items())
        target.replace(output)
    line = f'{hashlib.sha256(output.read_bytes()).hexdigest()}  {output.name}\n'
    output.with_suffix('.zip.sha256').write_text(line)
    print('PASS', len(entries), 'entries', line.strip())


if __name__ == '__main__':
    export()
