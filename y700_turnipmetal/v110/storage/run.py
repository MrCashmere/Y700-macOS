#!/usr/bin/env python3
# SPDX-License-Identifier: LicenseRef-MITNC-1.0
"""FC 1.1 UFS completion-worker source candidate. CPU-only/offline; never open disks or a kernel."""
import argparse
import hashlib
import json
import os
from pathlib import Path
import shutil
import subprocess as sp
import sys
import tempfile
HERE=Path(__file__).resolve().parent
ROOT=HERE.parents[2]
sys.path.insert(0,str(HERE.parents[1]/'v100'))
import storage as tm100
SYSTEM='c19de4b5e850b762a1ce3d471b4d2b8133ddfad8'
CHANGES={
    'UfsAsyncQueue.h':('753f64be707ec2bd91da069dc49e89219b67f3234f8c6d00f0be5601cacca3de','07dd6066822d20a9ae20ea169b6b08780eea4893b95d248faa1111c69809ae20'),
    'NativeUfs.cpp':('9998ec7d28b08544d16cff08f723ad7af4b5025f5e3574601bc0906a6bda63f9','9ca574aabd7800aed1a817b2f466d3912d817b16b9513dbb569f750d8e46610c'),
    'tests/async_queue.cpp':('c46263bf9ea066c9d7b0d61dde0eaa6315c3f319340982cc67c6d491e350539e','4c14ee5823f3cb15f0a577bc4097f9e4a3ddefd0c7eed8065de9e45d68d69bfc'),
}
KEPT={
    'StorageVote.h':'40e1ad3f3282acb011bc3665c2a16a6d02627caf7f04cb427b24c8e5713907a3',
    'Sm8750Bandwidth.h':'cb275aa93be0ee13d226fc241d85cb4d0af09ddfacf5480c623fd67b08ab3d5c',
    'RootTransportLayout.h':'32292da4156fbff22cec1e055d82a56503a046b6e1378308cf2fef75e056f9ca',
    'UfsCpuQos.h':'2caae831dd59828ede0d140f444e059fb1bbfe1b701c6e4015d9aa722555ef3f',
}
def sha(path):return hashlib.sha256(path.read_bytes()).hexdigest()
def check(path,version):
    for name,h in {**KEPT,**{n:v[version] for n,v in CHANGES.items()}}.items():
        p=path/name
        if p.resolve()!=p or sha(p)!=h:raise ValueError('changed or substituted FC UFS source: '+name)

def source_only(root,system,out):
    if sp.check_output(['git','-C',system,'rev-parse','HEAD'],text=True).strip()!=SYSTEM or sp.check_output(['git','-C',system,'status','--porcelain']):
        raise ValueError('TM100 fixed system input required')
    # Existing TM100 source staging only. Do not run its target builder.
    return tm100.stage(root,system,out)

def native_fragments(source,folder,candidate):
    def span(a,b):
        if source.count(a)!=1:raise ValueError('ambiguous completion function '+a)
        i=source.index(a);return source[i:source.index(b,i)]
    (folder/'native-state.inc').write_text(span('static constexpr unsigned kDeliveryWorkers','static thread_call_t gTimeoutCall'))
    (folder/'native-port.inc').write_text(span('  void scheduleDelivery (unsigned count)','  void armTimeout (uint64_t deadline)'))
    if candidate:
        (folder/'native-start.inc').write_text(span('static void hostDeliveryThread (void *, wait_result_t)','static void hostTimeoutWatchdog (thread_call_param_t'))
        # reset() is not synchronized. Fail if persistent workers could be
        # brought up before IRQ initialization has reached its successful state.
        enable=span('static void hostEnableInterrupt (void)\n{','  IOLog ("NativeUfs: interrupt mode enabled')
        order=['gAsyncEngine.reset (gSlotPool.count);','gIrqMode = true;','native_ufs_irq_mode = 1;','hostStartDelivery ();']
        if not all(enable.count(x)==1 for x in order) or sorted(order,key=enable.index)!=order:
            raise ValueError('persistent worker startup before the existing mode transition')

def compile_run(directory,source,exe,expected,extra=()):
    cxx=os.getenv('Y700_HOST_CXX',os.getenv('CXX','c++'))
    flags=['-std=c++17','-O1','-pthread','-Wall','-Wextra','-Werror','-fsanitize=address,undefined','-fno-sanitize-recover=all']
    if sys.platform.startswith('linux'):flags.append('-no-pie')
    sp.run([cxx,*flags,'-I',directory,'-I',exe.parent,*extra,source,'-o',exe],check=True,timeout=150)
    r=sp.run([exe],text=True,stdout=sp.PIPE,stderr=sp.STDOUT,timeout=150)
    if r.returncode or any(x in r.stdout for x in ('runtime error:','ERROR: AddressSanitizer','ERROR: LeakSanitizer')) or not set(expected).issubset(r.stdout.splitlines()):
        raise RuntimeError(f'{source.name} failed ({r.returncode}): '+r.stdout)
    print(r.stdout,end='',flush=True)
    return r.stdout

def run(system,out):
    out=out.resolve();out.mkdir(parents=True,exist_ok=False)
    with tempfile.TemporaryDirectory(prefix='tm110-ufs-') as tmp:
        work=Path(tmp).resolve();old=source_only(ROOT,system.resolve(strict=True),work/'before');check(old,0)
        shutil.copytree(work/'before',out/'source',symlinks=True)
        new=out/'source'/tm100.UFS;check(new,0)
        sp.run(['git','apply','--no-index','--whitespace=error',HERE/'completion-worker.patch'],cwd=new,check=True,
               env={**os.environ,'GIT_CEILING_DIRECTORIES':str(new.parent)})
        check(new,1)
        tests={}
        for tree,candidate,expected in ((old,False,250),(new,True,231)):
            native_fragments((tree/'NativeUfs.cpp').read_text(),work,candidate)
            tests['native-candidate' if candidate else 'native-tm100']=compile_run(tree,HERE/'native-delivery.cpp',work/'run',
                [f'FC UFS native scheduling cases=50 checks={expected} mismatches=0'],['-DTM110'] if candidate else [])
        tests['old-queue']=compile_run(old,old/'tests/async_queue.cpp',work/'run',['ufs-async-queue: all tests passed'])
        tests['candidate-queue']=compile_run(new,new/'tests/async_queue.cpp',work/'run',[
            'FC UFS deterministic wake window: 512 callbacks; no lost or duplicate callback PASS',
            'FC UFS dedicated stress: 5000 rounds / 15000 callbacks / 4 workers, exactly once PASS',
            'ufs-async-queue: all tests passed'])
        tests['fc-delivery']=compile_run(new,ROOT/'y700_perf/ufs_delivery/delivery.cpp',work/'run',[
            'PASS UFS host delivery, ring wrap, nested drain, overlapping recoveries and four workers'],['-DUSE_HINT=1'])
        tests['fc-lease']=compile_run(new,HERE.parents[1]/'v100/ufs-lease.cpp',work/'run',[
            'PASS FC UFS observed-link vote qualification and paired lease'])
        check(new,1)
    result={'status':'PASS','scope':'FC source-only completion queue; fake memory and OS-call boundaries only; NO hardware/power/throughput conclusions',
            'system':SYSTEM,'fc_base':tm100.BASE,'upstream':'6d61acd81ae16768d64a16d3b2b22bd046ae9ea7',
            'changed':CHANGES,'kept':KEPT,'logs':tests}
    (out/'fc-storage-result.json').write_text(json.dumps(result,indent=2)+'\n')
    return result

if __name__=='__main__':
    p=argparse.ArgumentParser(description=__doc__)
    p.add_argument('--system',type=Path,required=True,help='unchanged exact TM100 system pin')
    p.add_argument('--out',type=Path,required=True,help='new source/host evidence directory')
    a=p.parse_args();run(a.system,a.out)
