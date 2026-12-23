#!/usr/bin/env python3
# SPDX-License-Identifier: LicenseRef-MITNC-1.0
"""Attach the external class to a disposable copy of the downstream kexts."""
import json
from pathlib import Path
import shutil
import sys

def stage(source, kexts):
    source, kexts = Path(source).resolve(), Path(kexts).resolve()
    if kexts.name != 'native-kexts':
        raise ValueError('expected a staging native-kexts directory')
    for original in ('base', 'work'):
        if kexts == Path(__file__).resolve().parents[2]/original/'native-kexts':
            raise ValueError('use a build copy of native-kexts')
    dp, gop = 'Sm8750Dp', 'NativeGopDisplay'
    ext = 'Y700ExternalDisplay'
    def read(path):
        return json.loads(path.read_text())
    def write(path, data):
        # Atomic replace so staging copies with hard links cannot alter source files.
        tmp = path.with_suffix(path.suffix+'.new')
        tmp.write_text(json.dumps(data, indent=2)+'\n')
        tmp.replace(path)
    def place(name, obj):
        target = kexts/name/obj
        tmp = target.with_suffix('.o.new')
        shutil.copyfile(source/obj, tmp)
        tmp.replace(target)
        return f'/build/native-kexts/{name}/{obj}'
    g = read(kexts/(gop+'.json'))
    e = read(source/(ext+'.json'))
    d = read(source/(dp+'.json'))
    if g['bundle'] != 'org.erhai.driver.NativeGopDisplay' or g['vtable']['class'] != gop:
        raise ValueError('unexpected internal display descriptor or DP already staged')
    if e['vtable']['base'] != g['vtable']['base'] or e['libraries'] != g['libraries']:
        raise ValueError('external display ABI differs')
    entries = read(kexts/gop/'objects.json')
    if any(ext in name for name in entries):
        raise ValueError('duplicate external personality')
    persona = e['personalities'][ext]
    persona['CFBundleIdentifier'] = g['bundle']
    g['personalities'][ext] = persona
    g['vtable'] = [g['vtable'], e['vtable']]
    d['objects'] = f'/build/native-kexts/{dp}/objects.json'
    if not (kexts/dp/'NativeKextGlue.o').exists():
        raise ValueError('Sm8750Dp glue missing')
    entries.append(place(gop, ext+'.o'))
    objects = [place(dp, dp + suffix + '.o') for suffix in ('', 'Bridge', 'Out')]
    objects.append(f'/build/native-kexts/{dp}/NativeKextGlue.o')
    write(kexts/gop/'objects.json', entries)
    write(kexts/(gop+'.json'), g)
    write(kexts/dp/'objects.json', objects)
    write(kexts/(dp+'.json'), d)

if __name__ == '__main__':
    stage(*sys.argv[1:])
