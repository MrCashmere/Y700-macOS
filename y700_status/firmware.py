#!/usr/bin/env python3
# SPDX-License-Identifier: BSD-2-Clause-Patent
"""Assemble the integrated TB322FU overlays from local build inputs only."""
import hashlib
import json
import shutil
import struct
import sys
from pathlib import Path

import apps
import project

root = apps.root
sys.path.insert(0, str(root / 'y700_native'))
import build_native as native
from build_native import av, display


def build_project():
    apps.build()
    files = [apps.binary] + [
        Path('Contents/Resources') / (lang + '.lproj') / 'Localizable.strings'
        for lang in ('en', 'zh-Hans')
    ]
    project.build(replacements=[(apps.orig / f, apps.app / f) for f in files])

    def inventory(directory):
        records = json.loads((directory / 'inventory.json').read_bytes())['records']
        return {json.dumps(r, sort_keys=True) for r in records}

    before, after = inventory(project.volume), inventory(project.work)
    changed = {'/image/Project/opt/erhai/libexec/sm8750-rotated',
               '/image/Project/opt/erhai/Applications/ErhaiStatus.app/' + str(apps.binary)}
    for diff in (before - after, after - before):
        assert len(diff) == 2 and {json.loads(item)['path'] for item in diff} == changed
    image = (project.work / 'project.img').read_bytes()
    for f in [apps.stage / 'sm8750-rotated', *(apps.app / f for f in files)]:
        assert image.count(f.read_bytes()) == 1, f


def build_board(here, extra=None, boot_args_fn=None, tags=(), extra_modules=()):
    if not __debug__:
        raise RuntimeError('Build with assertions enabled')
    checking = '--check' in sys.argv
    if not checking:
        build_project()
    work = apps.stage.parent / here.name
    work.mkdir(exist_ok=True, parents=True)
    display.work = av.W = work
    display.k = av.K = work / 'native-kexts'
    display.d = display.k / 'Sm8750Dpu'

    def overlays():
        native.overlay(['-DY700_BUILTIN', '-I', apps.service.here, '-I', root / 'y700_native'])
        if extra:
            extra()
        if not checking:
            shutil.copyfile(project.work / 'inventory.json', work / 'desktop/volumes/inventory.json')

    dest = here / 'candidate'
    display.build(overlays, dest, project_dir=project.work, boot_args_fn=boot_args_fn, extra_modules=extra_modules)
    if checking:
        return
    data = (dest / 'BOOT.BIN').read_bytes()
    assert len(data) == 1040 + sum(struct.unpack_from('<4I', data))
    assert data.endswith(project.packed.read_bytes() + project.trust.read_bytes())
    for tag in (b'Y700Power: short press', b'Y700Native: auxiliary', *tags):
        assert tag in data, tag
    print('PASS', dest / 'BOOT.BIN', hashlib.sha256(data).hexdigest())


if __name__ == '__main__':
    build_board(apps.here)
