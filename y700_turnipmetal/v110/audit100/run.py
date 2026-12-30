#!/usr/bin/env python3
# SPDX-License-Identifier: LicenseRef-MITNC-1.1
"""Additional R11-R110 independent behavioral audit; exact current full stage required."""
import argparse
import hashlib
import importlib
import json
import os
from pathlib import Path
import subprocess as sp
import sys
HERE=Path(__file__).resolve().parent
ROOT=HERE.parents[2]
sys.path.insert(0,str(HERE.parent/'ci'))
import host
GROUPS=(('audio',11,30),('display',31,50),('radio',51,70),('storage',71,90),('input',91,110))
def sha(p):return hashlib.sha256(p.read_bytes()).hexdigest()
def identity():
    g=lambda *a:host.git(ROOT,*a)
    if g('status','--porcelain','--untracked-files=all','--ignore-submodules=none'):
        raise ValueError('audit100 requires a clean checkout')
    return {'commit':g('rev-parse','HEAD'),'tree':g('rev-parse','HEAD^{tree}')}
def toolchain():
    row={}
    for k,name,default in [('cxx','Y700_HOST_CXX','c++'),('cc','Y700_HOST_CC','cc')]:
        exe=os.environ.get(name,os.environ.get('CXX' if k=='cxx' else 'CC',default))
        row[k]={'version':sp.check_output([exe,'--version'],text=True).splitlines()[0],
                'target':sp.check_output([exe,'-dumpmachine'],text=True).strip()}
    row['python']=sys.version.split()[0]
    return row
def main():
    p=argparse.ArgumentParser(description=__doc__)
    p.add_argument('--stage',required=True,type=Path)
    p.add_argument('--out',required=True,type=Path)
    a=p.parse_args();stage=a.stage.resolve();out=a.out.resolve()
    if a.out.is_symlink() or out.exists() or out.is_relative_to(ROOT) or out.is_relative_to(stage):
        p.error('new external output required')
    ref=identity();full=stage/'verification.json';base=host.receipt(full,ref)
    res={'schema':1,'scope':'Linux host-only; not target integration/boot/runtime/device or release',
         'downstream':ref,'board':'TB322FC','source_inputs':base['source_inputs'],
         'full_receipt_sha256':sha(full),'toolchain':toolchain(),
         'audit_source_digests':{str(x.relative_to(ROOT)):sha(x) for x in sorted(HERE.iterdir()) if x.is_file()},'rounds':{},'shared_context':{}}
    out.mkdir()
    def save():
        x=out/'verification.tmp';x.write_text(json.dumps(res,sort_keys=True,ensure_ascii=False,indent=2)+'\n');x.replace(out/'verification.json')
    for name,first,last in GROUPS:
        mod=importlib.import_module(name);rows=mod.run(stage,out/name)
        if set(rows)!={str(i) for i in range(first,last+1)}:raise ValueError(f'{name}: incomplete or duplicate round identities')
        for k,v in rows.items():
            if not isinstance(v,dict) or int(k)!=v.get('round',int(k)):raise ValueError('inconsistent round result: '+k)
            # Source metadata kept under a uniform key, without removing original evidence.
            if 'source' not in v:
                v['source']=v.get('source_files',v.get('source_file'))
            if v['source'] is None:raise ValueError('missing source dependency '+k)
            if not all(q in v for q in ('title_zh','input','source','checks','mismatches','comparison_type','comparison_result','limits')):
                raise ValueError('incomplete round evidence '+k)
            if v.get('status')=='PASS':
                if type(v['checks'])!=int or v['checks']<=0 or v['mismatches']!=0:raise ValueError('inconsistent PASS '+k)
            elif v.get('status')=='BLOCKED':
                if v['checks']!=0:raise ValueError('blocked round must not count checks '+k)
            else:raise ValueError('unexpected round status '+k+': '+str(v.get('status')))
            # Store large repetitive source/compile/fixture dictionaries once per exact JSON digest.
            # Every round retains its own contract, result, source names and ordered input description.
            for attr in ('source_digests','source_files','transitive_dependencies','compile','compile_flags','flags','toolchain','compiler','runtime','runtime_flags'):
                if attr not in v:continue
                context=v[attr]
                serialized=json.dumps(context,sort_keys=True,ensure_ascii=False,separators=(',',':')).encode()
                if len(serialized)<150:continue
                digest=hashlib.sha256(serialized).hexdigest()
                res['shared_context'][digest]=context
                v[attr]={'sha256_context':digest}
            res['rounds'][k]=v
        save()
    if set(res['rounds'])!=set(map(str,range(11,111))) or identity()!=ref or sha(full)!=res['full_receipt_sha256']:
        raise ValueError('incomplete audit or inputs changed')
    res['pass_count']=sum(v['status']=='PASS' for v in res['rounds'].values())
    res['blocked_count']=sum(v['status']=='BLOCKED' for v in res['rounds'].values())
    res['verified_host_scope']=True;save()
    print(f"{res['pass_count']} independently numbered host rounds PASS; {res['blocked_count']} BLOCKED")
    return 0
if __name__=='__main__':sys.exit(main())
