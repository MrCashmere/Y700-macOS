# SPDX-License-Identifier: LicenseRef-MITNC-1.0
"""Strict paired FC export, including the actual generated display source."""
import hashlib
import json
from pathlib import Path
import re
import tempfile
import subprocess
import tomllib
import stage_inventory as inv
HERE=Path(__file__).resolve().parent
PINS=tomllib.loads((HERE/'inputs.toml').read_text())
FC='7fd1e81b41c9795f7cb82776fdac843db0c66813'
LEGACY='c5dee36fa8637bc6b558168fc0609f5ae8750547'
ELDEN='7852d821cf7c3cbd8ce0e70f8d89fdf22c5aaf76'
NAME='fc-source.json'
DISPLAY=['panel/DpuFlip.cpp','dp/Internal.cpp','dp/drivers/soc/display/NativeGopDisplay/NativeGopDisplay.cpp',
         'dp/drivers/soc/dp/DpRelock.h','dp/drivers/soc/dp/Sm8750Dp.cpp',
         'dp/drivers/soc/dp/Sm8750DpBridge.h']

def sha(p):return hashlib.sha256(p.read_bytes()).hexdigest()

def base(commit,mesa,generic,display):
    if not re.fullmatch('[0-9a-f]{40}',commit):raise ValueError('need exact integration commit')
    return dict(format='fc-paired-source-v1',commit=commit,fc_base=FC,inputs=PINS,
                legacy=LEGACY,elden=ELDEN,mesa_headers=mesa,generic_sha256=generic,display_sha256=display)

def verify(root,expected,commit,require_mesa=False):
    inv.verify(root,expected)
    record=json.loads((root/NAME).read_bytes())
    if type(record.get('mesa_headers')) is not bool or record!=base(commit,record['mesa_headers'],record.get('generic_sha256'),record.get('display_sha256')):
        raise ValueError('FC paired source identity or pin mismatch')
    inv.verify(root/'generic',record['generic_sha256']);inv.verify(root/'display',record['display_sha256'])
    if json.loads((root/'generic/candidate.json').read_bytes())['inputs']!=PINS:raise ValueError('generic pins mismatch')
    d=root/'display'
    for path in DISPLAY:
        if not (d/path).is_file():raise ValueError('missing generated FC display source: '+path)
    raw=json.loads((d/'source-manifest.json').read_bytes())
    files={str(p.relative_to(d)):sha(p) for p in d.rglob('*') if p.is_file() and p not in (d/'source-manifest.json',d/inv.NAME)}
    if raw['legacy']!=LEGACY or raw['elden']!=ELDEN or raw['files']!=files:raise ValueError('actual FC display manifest mismatch')
    mesa=(root/'generic/mesa/include/vulkan/vulkan.h').is_file()
    if mesa!=record['mesa_headers'] or require_mesa and not mesa:raise ValueError('paired source lacks pinned Mesa headers')
    return {'root_sha256':expected,**record}

def export(args,repo,stage,display):
    def head():return subprocess.check_output(['git','--no-replace-objects','-C',repo,'rev-parse','HEAD'],text=True).strip()
    def clean():
        if subprocess.check_output(['git','-C',repo,'status','--porcelain','--untracked-files=all']):
            raise ValueError('commit the reviewed FC integration sources before staging')
    clean();commit=head()
    dest=args.fc_source_root.absolute()
    if dest.exists() or dest.is_symlink():raise ValueError('FC source root already exists')
    dest.parent.mkdir(parents=True,exist_ok=True)
    with tempfile.TemporaryDirectory(prefix='.fc-source-',dir=dest.parent) as tmp:
        root=Path(tmp)/'source';root.mkdir();generic=root/'generic';generic.mkdir()
        s,t=stage(args,generic)
        display.stage(s,t,args.system.resolve(),args.legacy.resolve(),args.elden.resolve(),root/'display')
        gh,_=inv.seal(generic);dh,_=inv.seal(root/'display')
        (root/NAME).write_text(json.dumps(base(commit,bool(args.mesa),gh,dh),sort_keys=True,indent=2)+'\n')
        h,n=inv.seal(root);verify(root,h,commit,require_mesa=bool(args.mesa))
        clean()
        if head()!=commit or dest.exists() or dest.is_symlink():raise ValueError('source HEAD or destination changed')
        root.rename(dest)
        print(f'FC paired source PASS: {n} regular files; FC_SOURCE_SHA256={h}; FC_COMMIT={commit}')

if __name__=='__main__':
    import argparse
    p=argparse.ArgumentParser(description=__doc__)
    p.add_argument('root',type=Path)
    p.add_argument('--expect',required=True)
    p.add_argument('--commit',required=True)
    p.add_argument('--require-mesa',action='store_true')
    a=p.parse_args()
    print(json.dumps(verify(a.root,a.expect,a.commit,a.require_mesa),sort_keys=True))
