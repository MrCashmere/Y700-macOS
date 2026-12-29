# SPDX-License-Identifier: LicenseRef-MITNC-1.0
"""Backport only the pictured driver and NIR source delta; keep the paired FC pins."""
from pathlib import Path
import hashlib
import json
import shutil
import subprocess

HERE = Path(__file__).resolve().parent

def _sha(path):
    return hashlib.sha256(path.read_bytes()).hexdigest()

def stage(tree):
    manifest = json.loads((HERE / 'manifest.json').read_text())
    paths = [tree / p for p in manifest['driver']]
    series = tree / 'mesa/series'
    empty = tree / 'mesa/9001-fc-empty-work.patch'
    for path, hashes in zip(paths, manifest['driver'].values()):
        if _sha(path) != hashes[0]:
            raise ValueError('graphics delta preimage mismatch: ' + path.name)
    for n, digest in manifest['payloads'].items():
        if _sha(HERE / n) != digest:
            raise ValueError('graphics patch mismatch: ' + n)
    lines = series.read_text().splitlines()
    if (not lines or lines[-1] != empty.name or
        _sha(empty) != manifest['existing_fc_empty_work_sha256'] or
        any(s.startswith(('0057-', '0058-', '0059-')) for s in lines)):
        raise ValueError('unexpected Mesa patch stack or missing local empty-shader fix')
    for n in ('heap.patch', 'vertex.patch'):
        subprocess.run(['patch', '-F', '0', '-f', '-p1', '-i', HERE / n],
                       cwd=tree, check=True, stdout=subprocess.PIPE)
    for path, hashes in zip(paths, manifest['driver'].values()):
        if _sha(path) != hashes[1]:
            raise ValueError('graphics delta output mismatch: ' + path.name)
    for n in sorted(k for k in manifest['payloads'] if k.startswith(('0058-', '0059-'))):
        for filename in (n, n+'.license'):
            dest = tree / 'mesa' / filename
            if dest.exists():
                raise ValueError('refusing duplicate ' + filename)
            shutil.copyfile(HERE / filename, dest)
            paths.append(dest)
        lines.append(n)
    series.write_text('\n'.join(lines)+'\n')
    return paths + [series]
