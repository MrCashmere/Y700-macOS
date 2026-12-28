#!/usr/bin/env python3
# SPDX-License-Identifier: LicenseRef-MITNC-1.0
"""Read-only identity gate for a locally built TurnipMetal 1.0 bundle; never sign or install."""
import argparse
import hashlib
import json
from pathlib import Path
import plistlib
import re
import stat
import subprocess as sp
import tomllib

HERE=Path(__file__).resolve().parent
PINS=tomllib.loads((HERE/'inputs.toml').read_text())
I='Contents/Info.plist'
D='Contents/MacOS/TurnipMetal'
C='Contents/Resources/libAdrenoCompiler.dylib'
K='Contents/Resources/compiler.identity'


def check(condition, label):
    if not condition: raise ValueError(label)


def digest(path):
    with path.open('rb') as f: return hashlib.file_digest(f,'sha256').hexdigest()


def unique(pairs):
    result={}
    for k,v in pairs:
        if k in result: raise ValueError('duplicate JSON field '+k)
        result[k]=v
    return result


def identity(src, shader):
    with src.open('rb') as f: h=hashlib.file_digest(f,'sha256')
    h.update(shader)
    return h.digest()


def source(repo, file):
    # Do not trust editable headers, ignored inputs or an implicit branch HEAD.
    return sp.check_output(['git','--no-replace-objects','-C',repo,'show',PINS['turnipmetal']['commit']+':'+file])


def verify(a):
    b=a.bundle; manifest=a.record
    check(b.name=='TurnipMetal.bundle' and b.is_dir() and not b.is_symlink(),'not a plain TurnipMetal.bundle')
    check(re.fullmatch('[0-9a-f]{64}',a.record_sha256) and digest(manifest)==a.record_sha256,'record digest does not match independent input')
    r=json.loads(manifest.read_bytes(),object_pairs_hook=unique)
    shader=source(a.turnipmetal,'shader_abi.h')
    gpu=source(a.turnipmetal,'gpu_abi.h')
    llvm=tomllib.loads(source(a.turnipmetal,'pins/metal-compiler.lock.toml').decode())['llvm']['version']
    abi=int(re.search(rb'GpuAbiVersion = ([0-9]+)',gpu)[1])
    chips=re.findall(r'\b0x44\w+',shader.decode())
    check((abi,chips)==(2,['0x44050001']),'unexpected pin family')
    sdk_hash=digest(a.sdk_settings)
    check(sdk_hash==PINS['target']['settings_sha256'],'SDKSettings differs from the exact official pin')
    expected={'turnipmetal':PINS['turnipmetal']['commit'],'mesa':PINS['mesa']['commit'],'llvm':llvm,'gpu_abi':abi,
              'chips':chips,'sdk':sdk_hash,'image':a.image_id}
    check(re.fullmatch('sha256:[0-9a-f]{64}',a.image_id) is not None,'expected immutable container image ID')
    check(json.loads(a.sdk_settings.read_bytes(),object_pairs_hook=unique).get('Version')=='26.1','SDK must be 26.1')
    for key,value in expected.items(): check(type(r.get(key)) is type(value) and r[key]==value,'wrong '+key)
    files={}
    for p in b.rglob('*'):
        mode=p.lstat().st_mode
        if stat.S_ISDIR(mode): continue
        check(stat.S_ISREG(mode),'non-regular bundle entry')
        files[p.relative_to(b).as_posix()]=digest(p)
    check({I,D,C,K}<=files.keys(),'incomplete driver/compiler/identity')
    check(r.get('files')==files,'bundle inventory or file hash mismatch')
    check((b/I).read_bytes()==source(a.turnipmetal,'driver/Info.plist'),'wrong driver plist')
    info=plistlib.loads((b/I).read_bytes())
    check(info['CFBundleExecutable']=='TurnipMetal' and info['CFBundleIdentifier']=='org.erhai.TurnipMetal','wrong bundle')
    check((b/K).read_bytes()==identity(a.unsigned_compiler,shader),'shader cache identity does not match unsigned compiler and pinned header')
    return {'file_count':len(files),'gpu_abi':abi,'cache_identity':(b/K).read_bytes().hex()}


def main():
    p=argparse.ArgumentParser(description=__doc__)
    for key in ['bundle','record','turnipmetal','sdk-settings','unsigned-compiler']:
        p.add_argument('--'+key,type=Path,required=True)
    p.add_argument('--record-sha256',required=True,help='trusted separate hash of TurnipMetal.json, not a value from inside it')
    p.add_argument('--image-id',required=True,help='trusted build container digest, not a mutable tag')
    args=p.parse_args()
    print(json.dumps(verify(args),sort_keys=True))
    print('PASS upstream-reference contents pair only (not FC integration provenance). OS signature policy, device boot/Metal execution NOT verified.')
if __name__=='__main__': main()
