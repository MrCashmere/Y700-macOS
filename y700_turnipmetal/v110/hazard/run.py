# SPDX-License-Identifier: LicenseRef-MITNC-1.0
"""Validate hazard lookup semantics in the actual generated FC8 userspace tree."""
import argparse
import hashlib
import json
import os
from pathlib import Path
import shutil
import subprocess as sp
import tempfile

HERE=Path(__file__).resolve().parent
OLD='20f51840c8c2849e208c6e60def9065c5ec51d14'
NEW='39d81f482b9b9487c342f113470ca6cd59a47a90'
BASE='1742d13b3c60e24b8de0e1f117b74b914a2fe15b'
PATCH='c4e384803ec248868a5ab697decb841e5d7571be'
HEADER='driver/Hazards.h'
TEST='tests/hazards.cpp'

def digest(data):return hashlib.sha256(data).hexdigest()

def git(repo,*args):
    env=dict(os.environ,GIT_NO_LAZY_FETCH='1',GIT_ALLOW_PROTOCOL='',GIT_TERMINAL_PROMPT='0')
    return sp.check_output(['git','--no-replace-objects','-C',repo,*args],env=env)

def pinned(repo,pin):
    if git(repo,'rev-parse','HEAD').decode().strip()!=pin or git(repo,'status','--porcelain','--untracked-files=all'):
        raise ValueError('fixed clean public graphics source required')

def pair(old,upstream,fc):
    pinned(old,OLD);pinned(upstream,NEW)
    before=git(old,'show',OLD+':'+HEADER)
    after=(fc/HEADER).read_bytes()
    base=git(upstream,'show',BASE+':'+HEADER)
    test=git(upstream,'show',BASE+':'+TEST)
    if git(upstream,'show',PATCH+'^:'+HEADER)!=before or git(upstream,'show',PATCH+':'+HEADER)!=base:
        raise ValueError('hazard cohort is not the exact reviewed single change')
    manifest=json.loads((fc/'fc-surface-pair.json').read_text())
    change=b'State &operator[](Memory *memory)'
    borrowed=b'State &operator[](Memory *const &memory)'
    if (manifest.get('status')!='MATCHED_FC8_SOURCE_PAIR' or manifest.get('hardware_tested') is not False or
        manifest.get('fallback',{}).get('userspace_cohort')!=BASE or
        manifest.get('files',{}).get(HEADER)!=digest(after) or after!=base or before==after or
        before.count(change)!=1 or after.count(borrowed)!=1 or
        git(old,'show',OLD+':'+TEST)!=test):
        raise ValueError('unexpected generated FC8 hazard header/test')
    if before.replace(change,borrowed)!=after.replace(
        b'    // A hit already owns the memory in its entry. Let find take a strong reference only on a miss.\n',b''):
        raise ValueError('unreviewed hazard semantics changed')
    return before,after,test

def run(a):
    old,upstream,fc,out=(p.resolve() for p in (a.graphics101,a.graphics110,a.fc8,a.out))
    if a.out.is_symlink() or out.exists() or any(out.is_relative_to(p) for p in (HERE.parents[2],old,upstream,fc)):
        raise ValueError('new output outside every input required')
    before,after,test=pair(old,upstream,fc)
    out.parent.mkdir(parents=True,exist_ok=True)
    env=dict(os.environ)
    compiler=env.get('Y700_HOST_CXX',env.get('CXX','c++'))
    with tempfile.TemporaryDirectory(prefix='tm110-hazard-',dir=out.parent) as temp:
        root=Path(temp)
        for tag,header in (('before',before),('after',after)):
            unit=root/tag
            (unit/'driver').mkdir(parents=True);(unit/'tests').mkdir()
            (unit/HEADER).write_bytes(header);(unit/TEST).write_bytes(test)
            for entry,name in ((unit/TEST,'upstream'),(HERE/'replay.cpp','stress')):
                binary=unit/name
                flags=['-std=c++20','-Wall','-Wextra','-Werror','-O1','-g','-pthread',
                       '-fsanitize=address,undefined','-fno-sanitize-recover=all']
                if os.uname().sysname=='Linux':flags+=['-fno-pie','-no-pie']
                sp.run([compiler,*flags,'-I',str(unit/'driver'),str(entry),'-o',str(binary)],check=True,env=env)
                print(tag,name,flush=True)
                sp.run([str(binary)],check=True,env=env)
        # Reject a changed generated header even when its mutable manifest is
        # changed to agree. Exact public object contents remain authoritative.
        negative=root/'negative'
        (negative/'driver').mkdir(parents=True)
        drift=after+b'\n// unrelated source drift\n'
        (negative/HEADER).write_bytes(drift)
        m=json.loads((fc/'fc-surface-pair.json').read_text())
        m['files'][HEADER]=digest(drift)
        (negative/'fc-surface-pair.json').write_text(json.dumps(m))
        try:pair(old,upstream,negative)
        except ValueError:print('negative altered header plus altered receipt rejected')
        else:raise ValueError('unexpected accepted source drift')
    out.mkdir()
    result={'source_before':OLD,'source_after':BASE,'precise_change':PATCH,'header_before_sha256':digest(before),
            'header_after_sha256':digest(after),'upstream_fixture_sha256':digest(test),'passes':4,
            'source_drift_rejected':True,'objective_c_arc':'UNVERIFIED: C++ memory stand-in',
            'gpu':'NOT RUN','hardware':'NOT RUN'}
    (out/'hazard-replay.json').write_text(json.dumps(result,sort_keys=True,indent=2)+'\n')
    print(json.dumps(result,sort_keys=True))

def main():
    p=argparse.ArgumentParser(description=__doc__)
    for n in ('graphics101','graphics110','fc8','out'):p.add_argument('--'+n,type=Path,required=True)
    run(p.parse_args())
if __name__=='__main__':main()
