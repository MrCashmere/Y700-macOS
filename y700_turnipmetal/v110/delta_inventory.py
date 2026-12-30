# SPDX-License-Identifier: LicenseRef-MITNC-1.0
"""Inventory pinned public Git metadata only. No checkout, fetch, driver, build or device operation."""
import argparse
import collections
import json
import os
from pathlib import Path
import subprocess
import sys

PINS = {
    'system': ('c19de4b5e850b762a1ce3d471b4d2b8133ddfad8', '7e6ee045c7da64aacc8f24fb7ec8e6a7ea2e34e0', 104, 275),
    'turnipmetal': ('20f51840c8c2849e208c6e60def9065c5ec51d14', '39d81f482b9b9487c342f113470ca6cd59a47a90', 32, 100),
}


def area(family, path):
    p = path.lower()
    if family == 'turnipmetal':
        if p.startswith('mesa/'): return 'mesa'
        if p.startswith('compiler/'): return 'air-compiler'
        if p.startswith('driver/') or p == 'surfacepixels.h': return 'metal-runtime-and-pixel-contract'
        if p.startswith(('tests/', 'tools/', 'bench/', '.github/')): return 'reference-tooling'
        return 'docs-and-provenance'
    # Prefix classification only, including exclusions. Never read blobs from protected routes.
    if (p.startswith(('boot/', 'kernel/', 'image/', 'tools/boot', 'tools/installer', 'tests/installer/',
                      'tests/image/', 'tests/kernel/', 'drivers/common/crypto/', 'drivers/common/privilege/'))
            or any(s in p for s in ('/security/', 'entitlements', 'keystore'))): return 'out-of-scope-metadata'
    if p.startswith(('drivers/soc/display/', 'userland/gop-shot/', 'drivers/common/include/sm8750display',
                     'drivers/common/include/tests/display_follow')): return 'display-composition'
    if p.startswith(('drivers/soc/dp/', 'drivers/common/include/sm8750dp')): return 'display-port'
    if p.startswith('drivers/soc/gpu/'): return 'gpu-soc'
    if p.startswith(('drivers/soc/power/', 'drivers/board/erhai/pump/', 'drivers/common/include/sm8750power', 'drivers/common/policy/sm8750policy/')): return 'power-and-usbc'
    if p.startswith('drivers/soc/usb/'): return 'usb'
    if p.startswith('drivers/soc/bluetooth/'): return 'bluetooth'
    if p.startswith('drivers/soc/wifi/'): return 'wifi'
    if p.startswith('drivers/soc/ufs/'): return 'ufs'
    if p.startswith(('drivers/soc/audio/', 'userland/aop-audio-plugin/', 'drivers/soc/adsp/')): return 'audio'
    if p.startswith(('drivers/soc/input/', 'drivers/board/erhai/keyboard/', 'drivers/board/erhai/pen-charger/',
                     'drivers/board/erhai/touch/', 'drivers/soc/sensors/', 'userland/cover/', 'userland/osk/')): return 'input-and-sensors'
    if p.startswith(('tests/', 'tools/', 'userland/bench/')): return 'reference-tooling'
    if p.startswith(('boards/', 'pins/')): return 'board-and-pins'
    return 'docs-and-provenance'


def git(repo, *args):
    return subprocess.check_output(
        ['git', '--no-replace-objects', '-c', 'protocol.allow=never', '-c', 'protocol.https.allow=never',
         '-c', 'protocol.file.allow=never', '-C', str(repo), *args],
        env=dict(os.environ, GIT_NO_LAZY_FETCH='1', GIT_ALLOW_PROTOCOL='', GIT_OPTIONAL_LOCKS='0'))


def names(repo, a, b):
    out = git(repo, 'diff', '--no-renames', '--name-status', '-z', a, b, '--').decode('utf-8').split('\0')
    if out.pop() or len(out) % 2: raise ValueError('malformed name-status')
    return list(zip(out[::2], out[1::2]))


def ledger(name, repo):
    base, target, ncommit, npath = PINS[name]
    git(repo, 'merge-base', '--is-ancestor', base, target)
    commits = []
    for sha in git(repo, 'rev-list', '--reverse', '--topo-order', base+'..'+target).decode().splitlines():
        header, body = git(repo, 'cat-file', 'commit', sha).decode().split('\n\n', 1)
        parents = ' '.join(line[7:] for line in header.splitlines() if line.startswith('parent '))
        subject = body.splitlines()[0]
        if len(parents.split()) != 1: raise ValueError('merge requires explicit multi-parent policy')
        grouped = collections.Counter(area(name, path) for _, path in names(repo, parents, sha))
        commits.append(dict(sha=sha, subject=subject, changed_paths_by_area=dict(sorted(grouped.items()))))
    files = []
    for status, path in names(repo, base, target):
        if status not in ('A', 'D', 'M', 'T'): raise ValueError(status)
        files.append(dict(path=path, status=status, area=area(name, path)))
    if len(commits)!=ncommit or len(files)!=npath or len(set(f['path'] for f in files))!=npath:
        raise ValueError('incomplete fixed interval')
    return dict(base=base, target=target, commit_count=len(commits), changed_endpoint_path_count=len(files),
                area_counts=dict(sorted(collections.Counter(f['area'] for f in files).items())),
                commits=commits, changed_endpoint_paths=files)


def main():
    ap = argparse.ArgumentParser(description=__doc__)
    for key in PINS: ap.add_argument('--'+key, type=Path, required=True)
    ap.add_argument('--check', type=Path, help='compare exact UTF-8 output to an existing ledger')
    args = ap.parse_args()
    result = {k: ledger(k, getattr(args, k)) for k in PINS}
    output = (json.dumps(result, ensure_ascii=False, indent=2)+'\n').encode('utf-8')
    if args.check:
        if args.check.read_bytes()!=output: raise SystemExit('ledger mismatch')
        print('PASS metadata census: system 104 commits/275 paths; TurnipMetal 32 commits/100 paths')
    else:
        sys.stdout.buffer.write(output)


if __name__ == '__main__':
    main()
