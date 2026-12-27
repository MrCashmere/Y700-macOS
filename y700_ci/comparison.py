# SPDX-License-Identifier: LicenseRef-MITNC-1.0
"""Create read-only scheduler test inputs, separate from the pinned build sources."""
import os
from pathlib import Path
import runpy
import subprocess as sp

from evidence import ROOT, git


def prepare(parent, upstream):
    pins = runpy.run_path(str(ROOT/'y700_turnipmetal/scheduler/sources.py'))['PINS']
    if pins[15] != upstream:
        raise ValueError('comparison does not start at the build pin')
    source = ROOT.parent/'turnip-comparison-017'
    if 'Y700_COMPARISON_SOURCE' in os.environ:
        source = Path(os.environ['Y700_COMPARISON_SOURCE'])
        if not source.is_absolute() or not source.is_dir():
            raise ValueError('Y700_COMPARISON_SOURCE must name a local Git checkout')
    recent = parent/'turnip-comparison-017'
    older = parent/'turnip-comparison-016'
    if source.exists():
        if git('rev-parse', 'HEAD', root=source) != pins[17]:
            raise ValueError('unexpected scheduler comparison HEAD')
        sp.run(['git', 'clone', '-q', '--no-hardlinks', '--no-checkout', source, recent], check=True)
    else:
        sp.run(['git', 'init', '-q', recent], check=True)
        # Include both parents of every selected change in the fixed 301-commit interval.
        git('fetch', '--no-tags', '--depth=302', '-q',
            'https://github.com/yzddmr6/onepluspad-2pro-macos.git', pins[17], root=recent)
    for rev, count in ((15, '301'), (16, '114')):
        git('merge-base', '--is-ancestor', pins[rev], pins[17], root=recent)
        if git('rev-list', '--count', pins[rev]+'..'+pins[17], root=recent) != count:
            raise ValueError('incomplete comparison history')
    for number, path in ((17, recent), (16, older)):
        if number == 16:
            sp.run(['git', 'clone', '-q', '--no-hardlinks', '--no-checkout', recent, older], check=True)
        git('checkout', '--detach', '-q', pins[number], root=path)
        if git('rev-parse', 'HEAD', root=path) != pins[number] or git('status', '--porcelain', root=path):
            raise ValueError('unexpected scheduler fixture')
    return pins
