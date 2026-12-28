# SPDX-License-Identifier: LicenseRef-MITNC-1.0
"""Reproduce the FC old translator tests with its exact Rust pin and CPU Vulkan only.
This lane is the historical FC implementation, never 1.0 driver evidence.
"""
import argparse
import hashlib
import io
import json
import os
import shutil
from pathlib import Path
import subprocess as sp
import tarfile
import strictlog

ROOT=Path(__file__).resolve().parents[2]
PIN='46e7cc96a284150bdf19b4a6a7890b0a8bc0ef71'
NIGHTLY='nightly-2026-09-05'


def digest(path):
    return hashlib.sha256(path.read_bytes()).hexdigest()


def main():
    p=argparse.ArgumentParser(description=__doc__)
    p.add_argument('--translator',type=Path,required=True)
    p.add_argument('--icd',type=Path,required=True)
    p.add_argument('--out',type=Path,required=True)
    p.add_argument('--cargo-lock',type=Path,default=Path(__file__).parent/'coverage/legacy-Cargo.lock',help='required pinned public dependency ledger')
    p.add_argument('--jobs',type=int,default=1,choices=range(1,9),help='bounded Cargo jobs; original tests and features remain unchanged')
    a=p.parse_args()
    t=a.translator.resolve();out=a.out.resolve();icd=a.icd.resolve()
    if sp.check_output(['git','-C',t,'rev-parse','HEAD'],text=True).strip()!=PIN:raise ValueError('wrong FC translator pin')
    if not icd.is_file() or 'lvp' not in icd.name:raise ValueError('explicit CPU lavapipe ICD required')
    version=sp.check_output(['rustup','run',NIGHTLY,'rustc','--version'],text=True).strip()
    targetlib=Path(sp.check_output(['rustup','run',NIGHTLY,'rustc','--print','target-libdir'],text=True).strip())
    llvm=targetlib.parent/'bin'
    if not (llvm/'llvm-as').is_file():raise ValueError('missing exact nightly LLVM tools')
    out.mkdir(parents=True,exist_ok=False);src=out/'src';src.mkdir()
    raw=sp.check_output(['git','-C',t,'archive',PIN])
    with tarfile.open(fileobj=io.BytesIO(raw)) as arc:arc.extractall(src,filter='data')
    patches=ROOT/'y700-macos/userland/metal/patches'
    sp.run(['git','init','-q',src],check=True)
    for name in (patches/'series').read_text().splitlines():
        if not name or name.startswith('#'):continue
        sp.run(['git','-C',src,'apply',patches/name],check=True)
    env=dict(os.environ,PATH=str(llvm)+os.pathsep+os.environ['PATH'],RUSTC_WRAPPER='',
             CARGO_TARGET_DIR=str(out/'target'),CARGO_BUILD_JOBS=str(a.jobs),VK_ICD_FILENAMES=str(icd),
             CARGO_PROFILE_DEV_DEBUG='0',CARGO_PROFILE_TEST_DEBUG='0',
             CARGO_PROFILE_DEV_INCREMENTAL='false',CARGO_PROFILE_TEST_INCREMENTAL='false',
             CARGO_PROFILE_DEV_RUSTFLAGS='-Zthreads=1 -Zuse-sync-unwind=yes',
             GIT_ALLOW_PROTOCOL='https:file')
    report={'pin':PIN,'rust':version,'icd_sha256':digest(icd),'status':'INCOMPLETE','lanes':{}}
    def record(): (out/'report.json').write_text(json.dumps(report,indent=2)+'\n')
    record()
    # Exact upstream source does not track Cargo.lock. Reuse only the recorded
    # public lock; fetch those dependencies, then test offline.
    expected='fa01689836917662082669042077c32c4fc46f2d57d04593fd13794005cc095e'
    if not a.cargo_lock.is_file() or digest(a.cargo_lock)!=expected:raise ValueError('missing or different exact legacy Cargo dependencies')
    shutil.copyfile(a.cargo_lock,src/'Cargo.lock')
    report['lanes']['dependency-lock']={'status':'PASS','reason':'exact recorded public lock'}
    record()
    report['cargo_lock_sha256']=digest(src/'Cargo.lock')
    r=strictlog.execute(['cargo','+'+NIGHTLY,'fetch','--locked','--target','x86_64-unknown-linux-gnu'],
                        out/'fetch.log',env=env,cwd=src,timeout=900)
    report['lanes']['dependency-fetch']=r;record()
    if r['status']!='PASS':raise RuntimeError('legacy dependency fetch failure')
    env['CARGO_NET_OFFLINE']='true'
    cmds=[
        ('unheld-colors',['-p','metal2vulkan-runtime','--lib','--','tests::unheld_colors'],{'RUSTFLAGS':'--cfg m2v_cpu_icd'},1),
        ('library-compat',['-p','metal2vulkan-air','-p','metal2vulkan','--lib','--','format_2_2',
             'a_reference_to_an_array_of_structs','engine_struct_array_reference','a_group_on_a_color_input_takes_the_fetch_s_order',
             'a_slot_texture_samples_through_an_argument_buffer_sampler','the_binder_writes_the_slot_and_the_argument_samplers'],{},2)
    ]
    import re
    for name,argv,extra,count in cmds:
        r=strictlog.execute(['cargo','+'+NIGHTLY,'test','--locked','--offline',*argv],out/(name+'.log'),
                            env=dict(env,**extra),cwd=src,timeout=1200)
        matches=re.findall(r'^test result: ok\. ([1-9][0-9]*) passed;', (out/(name+'.log')).read_text(errors='replace'),re.M)
        r['tests_passed']=list(map(int,matches))
        if len(matches)!=count:r['status']='FAIL'
        report['lanes'][name]=r;record()
        print(name,r,flush=True)
    report['status']='PASS' if all(x['status']=='PASS' for x in report['lanes'].values()) else 'FAIL'
    record()
    if report['status']!='PASS':raise RuntimeError('legacy tests failed')
if __name__=='__main__':main()
