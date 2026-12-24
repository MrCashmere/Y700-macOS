# SPDX-License-Identifier: LicenseRef-MITNC-1.0
"""Assemble the app-local test kit, then unpack it and test loading without opening a GPU."""
from pathlib import Path
import hashlib
import json
import os
import subprocess as sp
import tempfile
import zipfile
import driver as m

root = m.root
folder = 'Y700-H-OP1-Standalone'
release = root/'release'
destination = release/'Y700-Gen4-H-v0.14.8-Metal-OP1-Standalone.zip'
probe = 'y700-metal-probe'
suite = 'a830_suite.metallib'


def sha(data):
    return hashlib.sha256(data).hexdigest()


def package():
    if not __debug__:
        raise RuntimeError('requires Python assertions')
    os.umask(0o077)
    local_patch_sha = m.verify(m.src)
    dist = m.src/'build/dist'
    paths = {n: dist/n for n in m.required}
    paths.update({
        'README.md': root/'Standalone.md',
        'run.sh': root/'probe/run.sh',
        probe: root/'probe/out'/probe,
        suite: m.src/'build/suite'/suite,
    })
    for n in ('THIRD-PARTY.md', 'NOTICES.md', 'LicenseRef-MITNC-1.0.txt'):
        paths[n] = root/n
    assert all(p.is_file() and not p.is_symlink() for p in paths.values())
    files = {n: p.read_bytes() for n, p in paths.items()}
    assert sha(files[suite]) == m.suite_sha
    assert files[m.marker] == (sha(files[m.plugin])+'\n').encode()
    build = json.loads(files[m.contents+'Resources/gpu-build.json'])
    assert build['commit'] == m.commit and build['patch_sha256'] == local_patch_sha
    files['SHA256SUMS'] = ''.join(f'{sha(b)}  {n}\n' for n, b in sorted(files.items())).encode()
    release.mkdir(exist_ok=True)
    with tempfile.TemporaryDirectory(dir=release) as temp:
        tmp = Path(temp)
        target = tmp/destination.name
        with zipfile.ZipFile(target, 'x') as z:
            for n, b in sorted(files.items()):
                info = zipfile.ZipInfo(f'{folder}/{n}')
                info.external_attr = (0o100755 if n in (probe, m.plugin, 'run.sh') else 0o100644) << 16
                info.compress_type = zipfile.ZIP_DEFLATED
                z.writestr(info, b)
        sp.run(['ditto', '-x', '-k', target, tmp], check=True)
        work = tmp/folder
        assert {str(f.relative_to(work)): f.read_bytes() for f in work.rglob('*') if f.is_file()} == files
        sp.run(['shasum', '-a', '256', '-c', 'SHA256SUMS'], cwd=work, check=True)
        for name in (probe, m.plugin):
            assert sp.check_output(['lipo', '-archs', work/name]).strip() == b'arm64e'
        for name in (probe, m.bundle):
            sp.run(['codesign', '--verify', '--strict', '--deep', work/name], check=True)
        for mode in ('selftest', 'load'):
            sp.run(['sh', 'run.sh', mode], cwd=work, check=True, timeout=60)
        target.replace(destination)
    line = f'{sha(destination.read_bytes())}  {destination.name}\n'
    destination.with_suffix('.zip.sha256').write_text(line)
    print('PASS', line.strip())


if __name__ == '__main__':
    package()
