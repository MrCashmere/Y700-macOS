# SPDX-License-Identifier: LicenseRef-MITNC-1.0
"""Install and check one signed, locally built G7 pair. No host GPU activation."""
import hashlib
import json
import os
from pathlib import Path
import plistlib
import subprocess

default = Path(__file__).resolve().parents[2] / 'integration/native-metal/g3-g5/g7/G7'
source = Path(os.environ.get('Y700_G7_DIR', default)).resolve()
# Pin the offline distribution manifest, not a device image or trust cache.
manifest_sha = '7288c43e8670ab9746cba9c3328cc837d44303ba70d7dab484736dd9d5509a1d'
extensions = 'System/Library/Extensions/'
# F failed WindowServer's Metal compositor probe. Keep G7 out of discovery paths.
isolated = 'opt/erhai/libexec/y700-g7/'
bundle = 'NativeAdrenoMetal.bundle'
marker = 'NativeAdrenoMetal.publish'
contents = bundle + '/Contents/'
plugin = contents + 'MacOS/NativeAdrenoMetal'
legacy = extensions + contents + 'MacOS/libvulkan_freedreno.dylib'
required = {marker, plugin, contents+'Info.plist', contents+'Resources/gpu-build.json',
            contents+'_CodeSignature/CodeResources'}

def digest(path):
    return hashlib.sha256(path.read_bytes()).hexdigest()

def manifest():
    data = (source/'SHA256SUMS').read_bytes()
    if hashlib.sha256(data).hexdigest() != manifest_sha:
        raise ValueError('unrecognized G7 manifest')
    return {name: value for value, name in (line.split('  ', 1)
            for line in data.decode().splitlines())}

def check_pair(directory):
    hashes = manifest()
    tree = directory/bundle
    files = {p.relative_to(directory).as_posix() for p in tree.rglob('*') if p.is_file()}
    if files != required - {marker} or tree.is_symlink():
        raise ValueError('unexpected NativeAdrenoMetal bundle layout')
    for name in sorted(required):
        path = directory/name
        if path.resolve() != path or not path.is_file() or digest(path) != hashes[name]:
            raise ValueError('invalid G7 file '+name)
    if (directory/marker).read_bytes() != (digest(directory/plugin)+'\n').encode():
        raise ValueError('unpaired publication marker')
    info = plistlib.loads((directory/contents/'Info.plist').read_bytes())
    meta = json.loads((directory/contents/'Resources/gpu-build.json').read_bytes())
    if (info['NSPrincipalClass'] != 'NativeAdrenoMetalDevice' or
            info['CFBundleExecutable'] != 'NativeAdrenoMetal' or
            meta['backend'] != 'native-metal-v2' or 'pm4-a830' not in meta['stack']):
        raise ValueError('wrong Metal backend')
    subprocess.run(['codesign','--verify','--deep','--strict',tree],check=True)
    if subprocess.check_output(['lipo','-archs',directory/plugin]).strip() != b'arm64e':
        raise ValueError('expected arm64e G7')

def files():
    check_pair(source)
    return {isolated+name: source/name for name in sorted(required)}

def notices():
    result = bytearray()
    for name, expected in manifest().items():
        if name not in ('LICENSE', 'mesa-license.rst') and not name.startswith('mesa-licenses/'):
            continue
        body = (source/name).read_bytes()
        if hashlib.sha256(body).hexdigest() != expected:
            raise ValueError('invalid license '+name)
        result.extend(b'\n### '+name.encode()+b'\n\n````text\n'+body+b'\n````\n')
    return bytes(result)
