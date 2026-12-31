#!/usr/bin/env python3
# SPDX-License-Identifier: LicenseRef-MITNC-1.0
"""1.1.0 partial source candidate for TB322FC. Offline only. No install or device actions."""
import argparse
import hashlib
import json
import os
from pathlib import Path
import platform
import shutil
import subprocess as sp
import sys
import tempfile

HERE=Path(__file__).resolve().parent
BASE=HERE.parent/'v100'
ROOT=HERE.parents[1]
LANES={'audit':'delta_inventory.py','display':'display.py','graphics':'graphics/run.py','formats':'formats/gate.py','power':'board/power.py','air':'graphics/lavapipe.py','audio-gain':'media/run.py','bluetooth':'radio/run.py','wifi':'wifi/run.py','storage':'storage/run.py','orientation':'timing/run.py',
       'formats10':'formats10/run.py','async':'async_present/run.py','wifi-scan':'wifi_scan/run.py','hazard':'hazard/run.py','refresh':'refresh/run.py','selfcheck':'selfcheck/run.py','audit100':'audit100/run.py','audit210':'audit210/run.py','adsp':'adsp/stage.py','audit310':'audit310/run.py','audit510':'audit510/run.py'}
RECEIPT_SCHEMA=3

def repo_identity(env):
    # The complete Git tree includes every tracked FC, v100 and framework input,
    # not just files discovered below v110. Do not silently test a dirty tree.
    def git(*a):
        return sp.check_output(['git','--no-replace-objects','-C',str(ROOT),*a],env=env,text=True).strip()
    if git('status','--porcelain','--untracked-files=all','--ignore-submodules=none'):
        raise ValueError('a clean downstream checkout is required')
    commit=git('rev-parse','HEAD^{commit}')
    return {'commit':commit,'tree':git('rev-parse',commit+'^{tree}')}

def tool_identity(env):
    def first(command,*args):
        return sp.check_output([command,*args],text=True,env=env,stderr=sp.STDOUT).splitlines()[0]
    # CXX and Y700_HOST_CXX may differ, so record both rather than guessing.
    names={'cc':env.get('CC','cc'),'cxx':env.get('CXX','c++'),
           'host_cc':env.get('Y700_HOST_CC',env.get('CC','cc')),
           'host_cxx':env.get('Y700_HOST_CXX',env.get('CXX','c++'))}
    return {'python':platform.python_version(),'git':first('git','--version'),
            'compilers':{k:{'command':Path(c).name,'version':first(c,'--version'),'target':first(c,'-dumpmachine')} for k,c in names.items()}}

def expected_status(result, expected):
    if result['sanitizer_lines'] or result['exit'] != expected:
        return 'FAIL'
    return 'PASS (expected rejection)' if expected else 'PASS'

def check_receipt_rules():
    # Especially: an unexpectedly accepted unsafe pair (exit 0) is a failure.
    for expected in (0,3):
        for code in (0,1,3,124):
            for diagnostics in (0,1):
                status=expected_status({'exit':code,'sanitizer_lines':diagnostics},expected)
                if status.startswith('PASS') != (code==expected and not diagnostics):
                    raise RuntimeError('fail-closed evidence regression')
    return 16

def runall(argv,env):
    p=argparse.ArgumentParser(description='Rebuild and verify FC experimental 1.1 source lanes; requires all fixed public inputs locally.')
    for n in ('system101','system110','graphics101','graphics110','legacy','elden','mesa','out'):
        p.add_argument('--'+n,type=Path,required=True)
    a=p.parse_args(argv)
    paths={k:v.resolve() for k,v in vars(a).items()}
    out=paths.pop('out')
    if a.out.is_symlink() or out.exists() or any(out.is_relative_to(x) for x in (ROOT,*paths.values())):
        p.error('new output outside every source checkout required')
    out.mkdir(parents=True)
    env=env|{'Y700_ELDEN_SOURCE':str(paths['elden']),'Y700_TM03':'1',
             'PYTHONPATH':str(BASE)+os.pathsep+str(ROOT)}
    sys.path.insert(0,str(BASE))
    import strictlog
    result={'schema':RECEIPT_SCHEMA,'board':'TB322FC','source_target':'1.1.0','scope':'partial source integration',
            'platform':platform.platform(),'source_inputs':{},'lanes':{},
            'device_or_target':'NOT RUN','package':'NONE','complete_1_1_0':'NO'}
    # Bind the gate result to exact code, independent of commit author/time.
    # Only repo-contained functional sources are hashed; no user or firmware inputs.
    def stamp():
        impl=sorted(p for p in HERE.rglob('*') if p.is_file() and p.suffix in
                    ('.py','.h','.cpp','.inc','.patch','.c','.cc','.hpp','.hh','.m','.mm') and '__pycache__' not in p.parts)
        impl += [HERE.parent/'lab.py']
        return {str(p.relative_to(ROOT)):hashlib.sha256(p.read_bytes()).hexdigest() for p in impl}
    result['downstream']=repo_identity(env)
    result['toolchain']=tool_identity(env)
    result['integration_sources']=stamp()
    result['receipt_contract_cases']=check_receipt_rules()
    result['sanitizer_environment']={'leak_check_disabled': 'detect_leaks=0' in env.get('ASAN_OPTIONS','')}
    report=out/'verification.json'
    def save():
        tmp=report.with_suffix('.tmp')
        tmp.write_text(json.dumps(result,sort_keys=True,indent=2)+'\n');tmp.replace(report)
    for name,path in paths.items():
        # Mesa may be a local Git object store without a worktree. The graphics
        # lane reads only blobs at the immutable object, never its working tree.
        ref='410402205e4a54f6b596f30afbfa48903b2a574b^{commit}' if name=='mesa' else 'HEAD'
        result['source_inputs'][name]=sp.check_output(['git','-C',path,'rev-parse',ref],env=env,text=True).strip()
    def gate(name,argv,expect=0):
        log=out/(name+'.log')
        r=strictlog.execute([sys.executable,'-B',*argv],log,env=env,timeout=1200)
        r['status']=expected_status(r,expect)
        r['log_sha256']=hashlib.sha256(log.read_bytes()).hexdigest()
        result['lanes'][name]=r;save()
        print(name,r['status'],flush=True)
        if not r['status'].startswith('PASS'):
            raise SystemExit('stopped; see '+str(log))
    def opts(names):
        return [v for key in names.split() for v in ('--'+key,paths[key])]
    gate('inventory',[HERE/LANES['audit'],'--system',paths['system110'],'--turnipmetal',paths['graphics110'],'--check',HERE/'delta_inventory.json'])
    display=out/'display'
    gate('display-and-link',[HERE/LANES['display'],*opts('system101 graphics101 system110 legacy elden'),'--out',display])
    gate('compiler-cohort',[HERE/LANES['graphics'],'--turnipmetal',paths['graphics110'],'--previous',paths['graphics101'],'--mesa',paths['mesa'],'--out',out/'graphics'])
    gate('unsafe-color-pair-rejected',[HERE/LANES['formats'],*opts('graphics101 graphics110 system110'),'--fc',display,'--require-compatible'],3)
    gate('fc8-user-driver',[HERE/LANES['formats'],*opts('graphics101 graphics110 system110'),'--fc',display,'--emit-fc8',out/'fc8-user-driver','--require-compatible'])
    # Host-only conditional codec/pipe proof, with a separate mandatory refusal
    # of target support. Neither these artifacts nor async are used by FC8.
    ten=[HERE/LANES['formats10'],'--old',paths['graphics101'],'--new',paths['graphics110'],
         '--system',paths['system110'],'--fc',display]
    gate('fc10-conditional-source',[*ten,'--out',out/'formats10-host-only'])
    gate('fc10-target-rejected',[*ten,'--out',out/'formats10-forbidden-target','--require-target'],3)
    if (out/'formats10-forbidden-target').exists():
        raise SystemExit('a rejected target must not publish a source tree')
    async_args=[HERE/LANES['async'],'--graphics110',paths['graphics110']]
    gate('fc-async-source',[*async_args,'--out',out/'async-experiment'])
    gate('fc-async-target-rejected',[*async_args,'--out',out/'async-forbidden-target','--require-target'],3)
    if (out/'async-forbidden-target').exists():
        raise SystemExit('a rejected target must not publish a source tree')
    gate('fc-hazard-table',[HERE/LANES['hazard'],*opts('graphics101 graphics110'),'--fc8',
                            out/'fc8-user-driver','--out',out/'hazard'])
    gate('fc-ucsi-role',[HERE/LANES['power'],'--system',paths['system110'],'--out',out/'power'])
    gate('fc-capture-gain',[HERE/LANES['audio-gain'],'--system',paths['system110'],'--out',out/'audio-gain'])
    gate('fc-bluetooth-scan',[HERE/LANES['bluetooth'],'--out',out/'bluetooth'])
    gate('fc-wifi-byte-rates',[HERE/LANES['wifi'],*opts('system101 system110'),'--out',out/'wifi'])
    gate('fc-wifi-scan-lifecycle',[HERE/LANES['wifi-scan'],'--wifi',out/'wifi',
                                   '--system',paths['system110'],'--out',out/'wifi-scan'])
    gate('fc-ufs-completion',[HERE/LANES['storage'],'--system',paths['system101'],'--out',out/'storage'])
    gate('fc-volume-orientation',[HERE/LANES['orientation'],'--system',paths['system110'],'--out',out/'orientation'])
    gate('fc-refresh-transaction',[HERE/LANES['refresh'],'--out',out/'refresh'])
    # Compare against the legacy host suite *on the new generated sources*. The
    # cursor lane consumes panel_model.inc from the panel lane. Tests can write
    # transient sources; never alter the production stage/manifest for the replay.
    with tempfile.TemporaryDirectory(prefix='tm110-fc-regress-') as tmp:
        test=Path(tmp)/'stage';shutil.copytree(display,test)
        lanes=['panel','dp','cursor','color','bands','blank-wake']
        if sys.platform=='darwin':lanes+=['panel-frame-personalities']
        else:result['lanes']['fc-panel-frame-personalities']={'status':'BLOCKED: needs Apple CF/IOKit framework runtime'}
        for lane in lanes:gate('fc-'+lane,[BASE/'display_candidate.py','test',lane,test])
    if repo_identity(env)!=result['downstream'] or stamp()!=result['integration_sources']:
        raise SystemExit('integration sources changed while verifying; run again on a clean checkout')
    result['verified_partial_scope']=True
    save()
    print(report)
def main():
    env=dict(os.environ,GIT_NO_LAZY_FETCH='1',GIT_ALLOW_PROTOCOL='',GIT_TERMINAL_PROMPT='0',PYTHONDONTWRITEBYTECODE='1')
    if sys.argv[1:2]==['all']:return runall(sys.argv[2:],env)
    if sys.argv[1:2] and sys.argv[1] in LANES:
        return sp.call([sys.executable,'-B',HERE/LANES[sys.argv[1]],*sys.argv[2:]],env=env)
    p=argparse.ArgumentParser(description=__doc__)
    p.add_argument('lane',choices=[*LANES,'all'],help='use LANE --help for fixed local input paths')
    if not sys.argv[1:]:p.print_help();return 0
    p.parse_args();return 2
if __name__=='__main__':sys.exit(main())
