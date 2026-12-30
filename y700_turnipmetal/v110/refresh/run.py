#!/usr/bin/env python3
# SPDX-License-Identifier: LicenseRef-MITNC-1.0
"""FC guarded display-mode restoration: real generated sources + CPU-only fault replay."""
import argparse
import hashlib
import json
import os
from pathlib import Path
import shutil
import subprocess as sp
import sys
import tempfile
from types import SimpleNamespace
HERE=Path(__file__).resolve().parent
ROOT=HERE.parents[2]
STAGE=HERE.parents[1]
TEST=STAGE/'test_modes.cpp'
SOURCES=Path('y700_refresh/dpu_refresh.cpp')
SHA=('b8b21964cd813d0d2fcceb2cfd08b3651873ca4754e6a461e2661ed6402245d2','071dc2fbc2430661c604dc1e7c61c8f93626ce292c6b01d63f85b3dc73ff38b2')
GOP='8247b952dde9df37d2935837cd403b09cab92039598b987c845d4da43b01b742'
TABLE='584bdc13151ff793e9a55a5d4c0552b479e9a7272982678727f3a0c26d476e76'
FIXTURE='76c2a01da482831c6d09dd2f4a370387e5d1c801803e1d417595a23182962a9c'
MARKERS=[
    'PASS mode block 0x41, exact size, forwarding, transaction snapshots and property failure',
    'PASS failed DRAM settlement leaves current mode and timing registers intact',
    'PASS TM03 wake calibration without re-registration or refresh copies, then normal idle',
    'PASS dual active lines, back porch, short-porch modes, uncertain and divergent timings',
    'PASS TB322FC zero COUNT_EN with two live links, rollover and rejected counter faults',
    'PASS 120 single invalid INTF reads, no unconfirmed publication, recovery and valid fetch repair',
    'TM03 refresh 192 injected, 0 false confirmations, 0 unsafe writes, 0 premature returns',
    'PASS TM03 refresh dual counters, rollover, delayed peer, timing readback and post-vote window',
    'PASS all panel rates and shared vote with no DP, QHD240 and UHD60',
    'PASS selected panel mode survives partial enumeration and retry, no 30 Hz switch',
    'PASS active first, 16 mode pairs (12 transitions), 96 failure cases, no false success',
]
sys.path.insert(0,str(STAGE));import refresh as tm100
sys.path.insert(0,str(HERE));import replay

def sha(f):return hashlib.sha256(f.read_bytes()).hexdigest()
def check(tree,version):
    for f,digest in ((tree/SOURCES,SHA[version]),(tree/'gop.cpp',GOP),(ROOT/'y700_refresh/refresh_table.h',TABLE),(TEST,FIXTURE)):
        if sha(f)!=digest:raise ValueError('unexpected FC generated input '+str(f))

def run(out):
    if os.environ.get('Y700_TM03_PANEL_144'):
        raise ValueError('this first 1.1 rollback lane is fixed to the approved four-mode FC table; opt-in 144 is distinct')
    if out.is_symlink():raise ValueError('new output, no symlink')
    out=out.resolve()
    if out.is_relative_to(ROOT):raise ValueError('output outside checkout required')
    out.mkdir(parents=True,exist_ok=False)
    cxx=os.getenv('Y700_HOST_CXX',os.getenv('CXX','c++'))
    flags=['-std=c++20','-O1','-Wall','-Wextra','-Werror','-fsanitize=address,undefined','-fno-sanitize-recover=all']
    if sys.platform.startswith('linux'):flags.append('-no-pie')
    result={'status':'PASS','scope':'four-mode FC source only; CPU fake MMIO, no device or target build/link',
            'source_sha256':SHA,'gop_sha256':GOP,'table_sha256':TABLE,'fixture_sha256':FIXTURE,'logs':{}}
    def checked(cmd,name,status,expected):
        r=sp.run(cmd,text=True,stdout=sp.PIPE,stderr=sp.STDOUT,timeout=180)
        if r.returncode!=status or r.stdout.splitlines()!=expected:
            raise RuntimeError(f'{name} failed ({r.returncode}): '+r.stdout)
        result['logs'][name]=r.stdout;print(r.stdout,end='',flush=True)
    with tempfile.TemporaryDirectory(prefix='fc110-refresh-') as tmp:
        work=Path(tmp).resolve();old=work/'old';old.mkdir()
        # Actual TM100 stage function; change only the host compiler command
        # (Linux need not have /usr/bin/clang++). Target builders never run.
        def wrapped(cmd,**kw):
            if cmd[0]=='/usr/bin/clang++':
                if [c for c in flags if c!='-no-pie']!=cmd[1:8]:raise ValueError('old test flags drift')
                return sp.run([cxx,*flags,*cmd[8:]],**kw,timeout=180)
            if cmd==[old/'test_modes']:
                return checked(cmd,'tm100-existing',0,MARKERS)
            raise ValueError('unexpected subprocess in source-only stage')
        previous=tm100.sp;tm100.sp=SimpleNamespace(run=wrapped)
        old_tm03=os.environ.get('Y700_TM03');os.environ['Y700_TM03']='1'
        try:tm100.prepare(old)
        finally:
            tm100.sp=previous
            if old_tm03 is None:os.environ.pop('Y700_TM03',None)
            else:os.environ['Y700_TM03']=old_tm03
        check(old,0)
        new=out/'source';(new/SOURCES).parent.mkdir(parents=True)
        shutil.copyfile(old/SOURCES,new/SOURCES);shutil.copyfile(old/'gop.cpp',new/'gop.cpp')
        sp.run(['git','apply','--no-index','--whitespace=error',HERE/'refused-mode.patch'],cwd=new,check=True,
               env={**os.environ,'GIT_CEILING_DIRECTORIES':str(new.parent)})
        check(new,1)
        replay.prepare(TEST,work/'rollback-model.cpp')
        for folder,candidate,wrong in ((old,False,144),(new,True,0)):
            sp.run([cxx,*flags,'-I',folder,'-I',ROOT/'y700_refresh','-I',STAGE,
                    '-DY700_TM03',work/'rollback-model.cpp','-o',work/'diff'],check=True,timeout=180)
            checked([work/'diff'],'tm110-focused' if candidate else 'tm100-focused',int(bool(wrong)),
                    [f'FC refresh refusal cases=168 checks=1848 mismatches={wrong}'])
        sp.run([cxx,*flags,'-I',new,'-I',ROOT/'y700_refresh','-DY700_TM03',TEST,'-o',work/'regression'],check=True,timeout=180)
        checked([work/'regression'],'tm110-existing',0,MARKERS);check(new,1)
    (out/'fc-refresh-result.json').write_text(json.dumps(result,indent=2)+'\n')
    return result

if __name__=='__main__':
    p=argparse.ArgumentParser(description=__doc__);p.add_argument('--out',type=Path,required=True)
    run(p.parse_args().out)
