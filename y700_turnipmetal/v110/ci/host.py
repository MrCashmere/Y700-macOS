# SPDX-License-Identifier: LicenseRef-MITNC-1.0
"""Standalone TM110 Linux host CI: fixed public input preparation, then offline verification."""
import argparse
import ast
from copy import deepcopy
import hashlib
import json
import os
from pathlib import Path
import re
import subprocess as sp
import sys
import time

HERE = Path(__file__).resolve().parent
V110 = HERE.parent
ROOT = HERE.parents[2]
BRANCH = 'refs/heads/astra/turnipmetal-1.1.0-integration-20261230'
MAIN = 'refs/heads/main'
BRANCH120 = 'refs/heads/astra/turnipmetal-1.2.0-integration-20261231'
BRANCH130 = 'refs/heads/astra/turnipmetal-1.3.0-integration-20270102'
BRANCHES = {MAIN, BRANCH, BRANCH120, BRANCH130}
PINS = {
    'system101': 'c19de4b5e850b762a1ce3d471b4d2b8133ddfad8',
    'system110': '7e6ee045c7da64aacc8f24fb7ec8e6a7ea2e34e0',
    'graphics101': '20f51840c8c2849e208c6e60def9065c5ec51d14',
    'graphics110': '39d81f482b9b9487c342f113470ca6cd59a47a90',
    'legacy': 'c5dee36fa8637bc6b558168fc0609f5ae8750547',
    'elden': '7852d821cf7c3cbd8ce0e70f8d89fdf22c5aaf76',
    'mesa': '410402205e4a54f6b596f30afbfa48903b2a574b',
}
# Any network step is separate and limited to these hard-coded public URLs.
URLS = {
    'system110': 'https://github.com/yzddmr6/onepluspad-2pro-macos.git',
    'graphics110': 'https://github.com/yzddmr6/TurnipMetal.git',
    'legacy': 'https://github.com/yzddmr6/onepluspad-2pro-macos.git',
    'elden': 'https://github.com/chenyuhao0628/legion-y700-gen4-macos.git',
    'mesa': 'https://gitlab.freedesktop.org/mesa/mesa.git',
}
# The 104 and 32 single-parent full intervals plus their old endpoints.
DEPTH = {'system110': 105, 'graphics110': 33, 'legacy': 1, 'elden': 1, 'mesa': 1}
# Complete inventory of handwritten TM110 native replay executables.
# Long LLVM/Mesa AIR replay is a separate optional lane, not represented as passed here.
PROGRAMS = {
    'audit510/osk_probe.cpp':'audit510 R339–350 (supplementary)',
    'audit510/display_probe.cpp':'audit510 R351–390 (supplementary)',
    'audit510/media_probe.cpp':'audit510 R391–430 (supplementary)',
    'audit510/graphics_probe.cpp':'audit510 R431–470 (supplementary)',
    'audit510/peripherals_probe.cpp':'audit510 R471–510 (supplementary)',
    'audit210/io/probe.cpp':'audit210 R191–210 (supplementary)',
    'audit210/peripheral/probe.cpp':'audit210 R171–190 (supplementary)',
    'audit210/media/probe.cpp':'audit210 R151–170 (supplementary)',
    'audit210/gpu/probe.cpp':'audit210 R131–150 (supplementary)',
    'audit210/pixel/probe.cpp':'audit210 R111–130 (supplementary)',
    'audit100/storage.cpp':'audit100 R71–80 (supplementary)',
    'audit100/storage_abi.cpp':'audit100 R81–90 (supplementary)',
    'audit100/input_probe.cpp':'audit100 R91–110 (supplementary)',
    'audit100/radio51_60.cpp':'audit100 R51–60 (supplementary)',
    'audit100/radio61_70.cpp':'audit100 R61–70 (supplementary)',
    'audit100/audio.cpp':'audit100 R11–30 (supplementary)',
    'audit100/display_dp.cpp':'audit100 R31–40 (supplementary)',
    'audit100/display_panel.cpp':'audit100 R41–50 (supplementary)',
    'selfcheck/probe.cpp':'selfcheck (supplementary, requires full receipt)',
    'frame_host.cpp':'display-and-link',
    'peripheral/aux-replay.cpp':'display-and-link',
    'graphics/scalar.cpp':'compiler-cohort',
    'graphics/control.cpp':'compiler-cohort',
    'formats/replay.cpp':'unsafe-color-pair-rejected / fc8-user-driver',
    'board/power_host.cpp':'fc-ucsi-role',
    'storage/native-delivery.cpp':'fc-ufs-completion',
    'wifi/counters_host.cpp':'fc-wifi-byte-rates',
    'timing/replay.cpp':'fc-volume-orientation',
    'media/gain_host.cpp':'fc-capture-gain',
    'radio/scan-replay.cpp':'fc-bluetooth-scan',
    'radio/worker-replay.cpp':'fc-bluetooth-scan',
    'formats10/replay.cpp':'fc10-conditional-source',
    'async_present/replay.cpp':'fc-async-source',
    'wifi_scan/scan_host.cpp':'fc-wifi-scan-lifecycle',
    'hazard/replay.cpp':'fc-hazard-table',
    # refresh generates an existing FC fixture at run time, not another tracked main.
}
PASS_V2 = {
    'inventory', 'display-and-link', 'compiler-cohort', 'fc8-user-driver',
    'fc-ucsi-role', 'fc-capture-gain', 'fc-bluetooth-scan',
    'fc-ufs-completion', 'fc-wifi-byte-rates', 'fc-volume-orientation',
    'fc-panel', 'fc-dp', 'fc-cursor', 'fc-color', 'fc-bands', 'fc-blank-wake',
}
REJECT_V2 = {'unsafe-color-pair-rejected'}
PASS_V3 = PASS_V2 | {'fc10-conditional-source','fc-async-source','fc-hazard-table',
                     'fc-wifi-scan-lifecycle','fc-refresh-transaction'}
REJECT_V3 = REJECT_V2 | {'fc10-target-rejected','fc-async-target-rejected'}
SCHEMAS = {2:(PASS_V2,REJECT_V2),3:(PASS_V3,REJECT_V3)}
BLOCKED = 'fc-panel-frame-personalities'
BLOCKED_TEXT = 'BLOCKED: needs Apple CF/IOKit framework runtime'

def guard_ci(env):
    if env.get('GITHUB_ACTIONS')=='true':
        event,ref=env.get('GITHUB_EVENT_NAME'),env.get('GITHUB_REF','')
        branch_event=event in ('push','workflow_dispatch') and ref in BRANCHES
        pr_event=(event=='pull_request' and env.get('GITHUB_BASE_REF')=='main'
                  and re.fullmatch(r'refs/pull/[1-9][0-9]*/merge',ref))
        if env.get('GITHUB_REPOSITORY')!='MrCashmere/Y700-macOS' or not (branch_event or pr_event):
            raise ValueError('TM110 workflow requires the project main/integration branch or a main PR merge ref')

def env_git(*, network=False):
    e={k:v for k,v in os.environ.items() if not k.startswith(('GIT_CONFIG_','GIT_TRACE','GIT_OBJECT_DIRECTORY','GIT_ALTERNATE_OBJECT_DIRECTORIES'))}
    # No credentials, no hooks, no inherited Git alias/config. Preserve TLS defaults.
    e.update(GIT_CONFIG_NOSYSTEM='1',GIT_CONFIG_GLOBAL=os.devnull,
             GIT_TERMINAL_PROMPT='0',GIT_ASKPASS='/bin/false',GIT_OPTIONAL_LOCKS='0',
             GIT_NO_LAZY_FETCH='1',GIT_ALLOW_PROTOCOL='https' if network else '',
             PYTHONDONTWRITEBYTECODE='1')
    return e

def git(path,*args,network=False):
    return sp.check_output(['git','--no-replace-objects','-c','core.hooksPath=/dev/null',
                            '-c','credential.helper=','-c','protocol.file.allow=never','-C',str(path),*args],
                           env=env_git(network=network),text=True).strip()

def new_out(path, excluded=()):
    q=path.resolve()
    if path.is_symlink() or q.exists() or any(q.is_relative_to(x.resolve()) for x in (ROOT,*excluded)):
        raise ValueError('new output directory outside all source checkouts required')
    return q

def existing_layout(args):
    return {key:(getattr(args,key) or args.inputs/key).resolve() for key in PINS}

def prepare(folder):
    root=new_out(folder);root.mkdir(parents=True)
    # Download exact revisions (not current main/tag metadata). No submodules,
    # remote scripts, packages or release assets. No execution during fetch.
    for key,url in URLS.items():
        dst=root/key;dst.mkdir()
        git(dst,'init','-q',*(['--bare'] if key=='mesa' else []))
        git(dst,'fetch','--no-tags','--depth='+str(DEPTH[key]),url,PINS[key],network=True)
        if git(dst,'rev-parse','FETCH_HEAD^{commit}')!=PINS[key]:
            raise ValueError('unexpected fetched revision '+key)
        if key!='mesa':
            git(dst,'checkout','-q','--detach',PINS[key])
    for key in ('system','graphics'):
        late=root/(key+'110');early=root/(key+'101')
        git(late,'merge-base','--is-ancestor',PINS[key+'101'],PINS[key+'110'])
        git(late,'worktree','add','--detach','-q',str(early),PINS[key+'101'])
    return {k:root/k for k in PINS}

def verify_inputs(paths):
    if set(paths)!=set(PINS) or len(set(paths.values()))!=len(PINS):
        raise ValueError('all seven distinct fixed input locations required')
    for key,path in paths.items():
        if not path.is_dir(): raise ValueError('source directory missing: '+key)
        is_mesa=key=='mesa'
        if git(path,'rev-parse',PINS[key]+'^{commit}')!=PINS[key]:
            raise ValueError('missing fixed commit '+key)
        if not is_mesa:
            if Path(git(path,'rev-parse','--show-toplevel')).resolve()!=path:
                raise ValueError('not a checkout root '+key)
            if git(path,'rev-parse','HEAD')!=PINS[key] or git(path,'status','--porcelain','--untracked-files=all'):
                raise ValueError('dirty or wrong HEAD '+key)
    # Reconstruct the full history/path inventory. No lazy object download.
    sp.run([sys.executable,'-B',str(V110/'delta_inventory.py'),
            '--system',str(paths['system110']),'--turnipmetal',str(paths['graphics110']),
            '--check',str(V110/'delta_inventory.json')],env=env_git(),check=True)

def discover():
    native={str(p.relative_to(V110)) for p in V110.rglob('*.cpp')
            if re.search(r'\bmain\s*\([^;{}]*\)\s*\{',p.read_text())}
    if native!=set(PROGRAMS):
        raise ValueError('TM110 native host executable inventory changed: '+str(sorted(native^set(PROGRAMS))))
    return len(native)

def validate(data,expected):
    # expected must be supplied by the caller, not inferred from the receipt.
    if (set(expected)!={'commit','tree'} or any(not isinstance(v,str) or
            not re.fullmatch('[0-9a-f]{40}',v) for v in expected.values()) or data.get('downstream')!=expected):
        raise ValueError('downstream commit/tree does not match the expected source')
    tc=data.get('toolchain',{}); comp=tc.get('compilers',{})
    if (not isinstance(tc.get('python'),str) or not tc['python'] or not str(tc.get('git','')).startswith('git version ')
            or set(comp)!={'cc','cxx','host_cc','host_cxx'} or any(not all(isinstance(v.get(k),str) and v[k] for k in ('command','version','target')) for v in comp.values())):
        raise ValueError('incomplete host toolchain identity')
    top={'source_inputs':PINS,'verified_partial_scope':True,
         'complete_1_1_0':'NO','device_or_target':'NOT RUN','package':'NONE'}
    if any(data.get(k)!=v for k,v in top.items()):
        raise ValueError('incomplete or wrong-scope report')
    schema=data.get('schema')
    if type(schema) is not int or schema not in SCHEMAS:
        raise ValueError('wrong receipt schema')
    passed,rejected=SCHEMAS[schema]
    lanes=data.get('lanes',{})
    if set(lanes)!=passed|rejected|{BLOCKED}: raise ValueError('missing or extra host lane')
    if lanes[BLOCKED]!={'status':BLOCKED_TEXT}: raise ValueError('Linux Apple framework gate must remain unrun')
    for key in passed|rejected:
        row=lanes[key]; expected=3 if key in rejected else 0
        status='PASS (expected rejection)' if expected else 'PASS'
        if (type(row.get('exit')) is not int or row['exit']!=expected or
                row.get('sanitizer_lines')!=0 or row.get('status')!=status or
                not re.fullmatch('[0-9a-f]{64}',row.get('log_sha256',''))):
            raise ValueError('failed, incomplete or unexpectedly accepted lane: '+key)

def verify_source_stamp(data,expected):
    # Every hashed implementation input must be the exact blob in the
    # caller's tested tree, not the current worktree or receipt's assertion.
    # The whole tree identity remains the wider shared-source binding.
    commit=expected['commit']
    prefixes=('y700_turnipmetal/v110/','y700_turnipmetal/lab.py')
    files=sp.check_output(['git','--no-replace-objects','-C',str(ROOT),'ls-tree','-r','-z',
                           commit,'--',*prefixes],env=env_git()).split(b'\0')
    suffixes={'.py','.h','.cpp','.inc','.patch'}
    if data['schema']>=3:suffixes.update(('.c','.cc','.hpp','.hh','.m','.mm'))
    actual={}
    for item in files:
        if not item:continue
        metadata,raw=item.split(b'\t',1)
        mode,kind,oid=metadata.decode('ascii').split()
        name=raw.decode('utf-8');rel=Path(name)
        if '__pycache__' in rel.parts or rel.suffix not in suffixes:continue
        if kind!='blob' or mode not in ('100644','100755'):
            raise ValueError('non-regular integration source: '+name)
        content=sp.check_output(['git','--no-replace-objects','-C',str(ROOT),'cat-file',
                                  'blob',oid],env=env_git())
        actual[name]=hashlib.sha256(content).hexdigest()
    if actual!=data.get('integration_sources'):
        raise ValueError('integration source stamp does not match the expected Git blobs')

def receipt(path,expected):
    data=json.loads(path.read_text());validate(data,expected)
    # Accept historical receipts only against an actual known commit and tree,
    # even when HEAD is the later evidence-only commit.
    if git(ROOT,'cat-file','-t',expected['commit'])!='commit' or git(ROOT,'rev-parse',expected['commit']+'^{tree}')!=expected['tree']:
        raise ValueError('expected commit does not point at the expected Git tree')
    # Read a literal only from the tested source tree; don't execute code from
    # an older commit or let a forged v2 schema omit newer v3 experimental gates.
    source=git(ROOT,'show',expected['commit']+':y700_turnipmetal/v110/run.py')
    nodes=ast.parse(source)
    versions=[node.value.value for node in nodes.body if isinstance(node,ast.Assign)
              and any(isinstance(t,ast.Name) and t.id=='RECEIPT_SCHEMA' for t in node.targets)
              and isinstance(node.value,ast.Constant)]
    if not versions and "result={'schema':2," in source:versions=[2]
    if versions!=[data['schema']]:
        raise ValueError('receipt schema does not match the tested runner')
    verify_source_stamp(data,expected)
    for name,row in data['lanes'].items():
        if name==BLOCKED:continue
        log=path.parent/(name+'.log')
        if log.is_symlink() or hashlib.sha256(log.read_bytes()).hexdigest()!=row['log_sha256']:
            raise ValueError('missing or changed lane log: '+name)
    return data

def selfcheck():
    # Pure in-memory negative controls; no network/device/filesystem writes.
    env={'GITHUB_ACTIONS':'true','GITHUB_REPOSITORY':'MrCashmere/Y700-macOS',
         'GITHUB_REF':BRANCH,'GITHUB_EVENT_NAME':'push'}
    for accepted in ({}, {'GITHUB_REF':MAIN}, {'GITHUB_REF':BRANCH120},
                     {'GITHUB_REF':MAIN,'GITHUB_EVENT_NAME':'workflow_dispatch'},
                     {'GITHUB_REF':'refs/pull/17/merge','GITHUB_EVENT_NAME':'pull_request',
                      'GITHUB_BASE_REF':'main'}):
        guard_ci(env|accepted)
    refusals=({'GITHUB_REF':'refs/heads/unrelated'},
              {'GITHUB_EVENT_NAME':'pull_request'},
              {'GITHUB_REPOSITORY':'other/repo'},
              {'GITHUB_REF':'refs/pull/17/head','GITHUB_EVENT_NAME':'pull_request','GITHUB_BASE_REF':'main'},
              {'GITHUB_REF':'refs/pull/17/merge','GITHUB_EVENT_NAME':'pull_request','GITHUB_BASE_REF':'unrelated'},
              {'GITHUB_EVENT_NAME':'pull_request_target'})
    for bad in refusals:
        try:guard_ci(env|bad)
        except ValueError:continue
        raise AssertionError('accepted unauthorized workflow context')
    expected={'commit':'1'*40,'tree':'2'*40}
    tools={'python':'3.12.0','git':'git version 2','compilers':{k:{'command':'c++','target':'x86_64-linux','version':'demo'} for k in ('cc','cxx','host_cc','host_cxx')}}
    num=0
    for version,(passed,rejected) in SCHEMAS.items():
        d={'schema':version,'downstream':expected.copy(),'toolchain':tools,'source_inputs':PINS.copy(),'verified_partial_scope':True,
           'complete_1_1_0':'NO','device_or_target':'NOT RUN','package':'NONE',
           'lanes':{key:{'exit':3 if key in rejected else 0,'sanitizer_lines':0,
                          'status':'PASS (expected rejection)' if key in rejected else 'PASS','log_sha256':'0'*64}
                    for key in passed|rejected}|{BLOCKED:{'status':BLOCKED_TEXT}}}
        validate(d,expected)
        badcases=[lambda x:x['lanes'].pop('inventory'),
                  lambda x:x['lanes']['unsafe-color-pair-rejected'].update(exit=0),
                  lambda x:x['lanes']['fc-panel'].update(sanitizer_lines=1),
                  lambda x:x['lanes'][BLOCKED].update(status='PASS'),
                  lambda x:x.update(verified_partial_scope=False),lambda x:x.update(package='install'),
                  lambda x:x['source_inputs'].update(mesa='0'*40),
                  lambda x:x['downstream'].update(commit='3'*40),lambda x:x['downstream'].update(tree='4'*40),
                  lambda x:x.pop('downstream'),lambda x:x['toolchain']['compilers'].pop('host_cxx'),
                  lambda x:x.update(schema=1),lambda x:x.update(schema=5-version)]
        if version==3:badcases += [lambda x:x['lanes']['fc10-target-rejected'].update(exit=0),
                                  lambda x:x['lanes']['fc-async-target-rejected'].update(exit=0)]
        for f in badcases:
            bad=deepcopy(d);f(bad);num+=1
            try:validate(bad,expected)
            except ValueError:continue
            raise AssertionError('accepted malformed aggregate receipt')
    print(f'PASS context restrictions 6/6 (5 accepted), receipt negatives {num}/{num}, native programs',discover())

def main():
    ap=argparse.ArgumentParser(description=__doc__)
    ap.add_argument('action', choices=('prepare','check','run','self-check','receipt'))
    ap.add_argument('--inputs',type=Path)
    for key in PINS:ap.add_argument('--'+key,type=Path)
    ap.add_argument('--out',type=Path)
    ap.add_argument('--report',type=Path)
    ap.add_argument('--expect-commit');ap.add_argument('--expect-tree')
    a=ap.parse_args()
    guard_ci(os.environ)
    start=time.monotonic();selfcheck()
    if a.action=='self-check':return
    if a.action=='receipt':
        if not all((a.report,a.expect_commit,a.expect_tree)):ap.error('--report, --expect-commit and --expect-tree are required')
        receipt(a.report,{'commit':a.expect_commit,'tree':a.expect_tree});print('PASS existing report and logs (not a new source run)');return
    if not a.inputs:ap.error('--inputs required')
    if a.action=='prepare':
        if any(getattr(a,key) for key in PINS):ap.error('prepare accepts only the fixed locations/URLs')
        verify_inputs(prepare(a.inputs));return
    paths=existing_layout(a);verify_inputs(paths)
    if a.action=='check':
        print(f'PASS fixed public source identities and complete inventory, {time.monotonic()-start:.3f}s');return
    if not sys.platform.startswith('linux'):raise ValueError('this hosted workflow is Linux only')
    if not a.out:ap.error('--out required')
    out=new_out(a.out,tuple(paths.values()))
    e=env_git()
    head=git(ROOT,'rev-parse','HEAD')
    if git(ROOT,'status','--porcelain','--untracked-files=all'):raise ValueError('CI source checkout must be clean')
    if os.environ.get('GITHUB_ACTIONS')=='true' and head!=os.environ.get('GITHUB_SHA'):
        raise ValueError('unexpected CI source revision')
    sp.run([sys.executable,'-B',str(V110/'run.py'),'all',*(arg for key in PINS for arg in ('--'+key,str(paths[key]))),
            '--out',str(out)],env=e,cwd=ROOT,check=True)
    receipt(out/'verification.json',{'commit':head,'tree':git(ROOT,'rev-parse',head+'^{tree}')})
    sp.run([sys.executable,'-B','-m','unittest','-v','test_unitoolkit.CandidateStatusTests'],
           cwd=ROOT/'UniToolKit',env=e,check=True)
    if git(ROOT,'rev-parse','HEAD')!=head or git(ROOT,'status','--porcelain','--untracked-files=all'):
        raise ValueError('source checkout changed during CI')
    print(f'PASS pinned TM110 partial Linux host CI, HEAD={head}, {time.monotonic()-start:.3f}s')

if __name__=='__main__':main()
