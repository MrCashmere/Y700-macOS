# SPDX-License-Identifier: LicenseRef-MITNC-1.0
"""Execute the formal Metal driver-contract only on independently identified local inputs.

Read-only Objective-C method/type/import compatibility, not execution, signing,
kext/KC construction or physical validation. No acquisition of Apple system data.
"""
from pathlib import Path
import argparse
import json
import os
import re
import stat
import struct
import subprocess as sp
import tempfile
import tomllib
import bundle
import strictlog

MAIN='dyld_shared_cache_arm64e'
HEX=re.compile('[0-9a-f]{64}')


def target_identity(system):
    pin=bundle.PINS['system']['commit']
    if sp.check_output(['git','--no-replace-objects','-C',system,'rev-parse','HEAD'],text=True).strip()!=pin:
        raise ValueError('wrong upstream system pin')
    raw=sp.check_output(['git','--no-replace-objects','-C',system,'show',pin+':pins/kernel-build.lock.toml'])
    lock=tomllib.loads(raw.decode())
    return {'build':lock['desktop_collection']['build'],'root_code_sha256':lock['macos_system']['root_code_sha256']}


def cache_inputs(directory,record,record_sha,target):
    # Caller must have legitimate access to this explicit directory and a
    # separately trusted build/file inventory. No discovery elsewhere.
    if not directory.is_dir() or directory.is_symlink() or not HEX.fullmatch(record_sha) or not record.is_file() or bundle.digest(record)!=record_sha:
        raise ValueError('missing trusted local cache manifest')
    r=json.loads(record.read_bytes(),object_pairs_hook=bundle.unique)
    if any(r.get(k)!=v for k,v in target.items()):raise ValueError('cache manifest has wrong paired desktop build or system code identity')
    files=r.get('files')
    if not isinstance(files,dict) or not files or MAIN not in files:raise ValueError('cache manifest must list base + exact subcache files')
    for name,h in files.items():
        if name!=MAIN and not re.fullmatch(MAIN+r'\.[A-Za-z0-9_.-]{1,80}',name):raise ValueError('unexpected cache filename')
        if not isinstance(h,str) or not HEX.fullmatch(h):raise ValueError('invalid cache member hash')
        p=directory/name
        if not p.is_file() or p.is_symlink() or not stat.S_ISREG(p.lstat().st_mode):
            raise ValueError('missing/nonregular cache member: '+name)
    main=directory/MAIN
    # Same versioned suffix table as the formal SharedCache reader. Constrain
    # every path and bounds before the reference reader is allowed to mmap it.
    with main.open('rb') as f:
        header=f.read(0x1d8)
        if len(header)!=0x1d8 or not header[:16].startswith(b'dyld_v1') or b'arm64e' not in header[:16]:
            raise ValueError('not the required arm64e dyld cache')
        offset,count=struct.unpack_from('<II',header,0x188)
        if count>1024 or offset+56*count>main.stat().st_size:
            raise ValueError('invalid subcache table bounds')
        f.seek(offset);table=f.read(56*count)
    expected={MAIN}
    for i in range(count):
        try:suffix=table[56*i+24:56*i+56].split(b'\0')[0].decode('ascii')
        except UnicodeError as error:raise ValueError('invalid cache suffix encoding') from error
        if not re.fullmatch(r'\.[A-Za-z0-9_.-]{1,31}',suffix) or MAIN+suffix in expected:
            raise ValueError('invalid or duplicate cache suffix')
        expected.add(MAIN+suffix)
    if set(files)!=expected:raise ValueError('cache manifest does not match exact mapped member set')
    for name,h in files.items():
        if bundle.digest(directory/name)!=h:raise ValueError('cache member SHA-256 mismatch: '+name)
    return files


def main():
    p=argparse.ArgumentParser(description=__doc__)
    for name in ['system','turnipmetal','bundle','record','sdk-settings','unsigned-compiler','shared-cache','cache-record','llvm','out']:
        p.add_argument('--'+name,type=Path,required=True)
    for name in ['record-sha256','image-id','cache-record-sha256']:p.add_argument('--'+name,required=True)
    a=p.parse_args()
    target=target_identity(a.system)
    bundle_receipt=bundle.verify(a)
    image=a.bundle/bundle.D
    with image.open('rb') as f:head=f.read(16)
    if len(head)!=16:raise ValueError('missing linked driver')
    magic,cpu,sub,kind=struct.unpack('<4I',head)
    if (magic,cpu,sub&0xffffff,kind)!=(0xfeedfacf,0x0100000c,2,8):raise ValueError('requires actual linked arm64e MH_BUNDLE driver')
    cache=a.shared_cache.resolve()
    if a.shared_cache.is_symlink():raise ValueError('explicit non-symlink cache directory required')
    members=cache_inputs(cache,a.cache_record,a.cache_record_sha256,target)
    for name in ('llvm-nm','llvm-objdump'):
        tool=a.llvm/'bin'/name
        if not tool.is_file() or '21.1.8' not in sp.check_output([tool,'--version'],text=True):
            raise ValueError('requires pinned LLVM 21.1.8 '+name)
    a.out.mkdir(parents=True,exist_ok=False)
    out=a.out.resolve()
    with tempfile.TemporaryDirectory(prefix='tm100-driver-contract-') as tmp:
        t=Path(tmp)
        for name in ('tests/driver_contract.py','tests/objc_images.py'):
            (t/Path(name).name).write_bytes(bundle.source(a.turnipmetal,name))
        # Actual formal manifest recipe, not a declaration/host substitute.
        result=strictlog.execute(['python3','-B',str(t/'driver_contract.py'),str(cache),str(image.resolve())],
            out/'driver-contract.log',env=dict(os.environ,PATH=str((a.llvm/'bin').resolve())+os.pathsep+os.environ['PATH'],PYTHONDONTWRITEBYTECODE='1'),timeout=900)
    (out/'driver-contract.json').write_text(json.dumps({'status':result['status'],'formal_test':result,'target_manifest_identity':target,
        'trusted_cache_record_sha256':a.cache_record_sha256,'cache_count':len(members),'bundle':bundle_receipt,
        'driver_sha256':bundle.digest(image),'log_sha256':bundle.digest(out/'driver-contract.log'),
        'scope':'static method/type/import compatibility only; no OS signature policy, kernel collection or runtime device result'},indent=2)+'\n')
    if result['status']!='PASS':raise RuntimeError('formal driver contract failed; inspect local log')
if __name__=='__main__':main()
