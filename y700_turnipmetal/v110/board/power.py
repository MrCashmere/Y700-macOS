# SPDX-License-Identifier: LicenseRef-MITNC-1.0
"""Generate the ordinary FC power-source observer and dual-port codec, then replay them.
No device operations, hardware builds or target image tooling."""
import argparse
import hashlib
import json
import os
from pathlib import Path
import re
import shutil
import subprocess as sp
import sys

HERE = Path(__file__).resolve().parent
ROOT = HERE.parents[2]
TM = ROOT/'y700_turnipmetal'
DUAL = ROOT/'y700_dual'
POWER = ROOT/'y700-macos/drivers/soc/power'
CODEC = POWER/'Sm8750Power'
COMMON = ROOT/'y700-macos/drivers/common/include'
SOURCE = '806807bac5cf358ffb999017d699f15f761264f5'
SOURCE_TREE = '7e6ee045c7da64aacc8f24fb7ec8e6a7ea2e34e0'
sys.path[:0] = [str(TM/'v100'), str(TM), str(DUAL), str(ROOT/'y700_peripherals')]
import additions
import power_candidate
import dock_sleep


def once(s, a, b):
    if s.count(a) != 1:
        raise ValueError('changed FC power contract: '+a)
    return s.replace(a, b)


OLD = '    c->last_error = valid || !c->stage_pd ? SM8750_CONTRACT_OK : SM8750_CONTRACT_RDO;'
NEW = '    c->last_error = valid || !c->stage_pd || !c->stage_sink ? SM8750_CONTRACT_OK : SM8750_CONTRACT_RDO;'


def stage(out, *, prior=False):
    """Reproduce TM100's board staging plus the FC dual worker (source only).
    Both consumers get the identical change; never replace the board owner."""
    power_candidate.stage(out)
    raw = (CODEC/'ChargeContract.h').read_text()
    header = raw if prior else once(raw, OLD, '    /* Only a sink asks with an RDO. */\n'+NEW)
    (out/'ChargeContract.h').write_text(header)
    # Pure source-generation recipe carried by the existing FC dual worker.
    # Do not call the historical overlay.py target tooling.
    key = 'static inline int sm8750_contract_receive('
    dual = once(header, key,
        'static unsigned route_change(Sm8750ChargeContract *, unsigned);\n'
        'static int commit_selected(Sm8750ChargeContract *, uint64_t);\n'
        'static int drain_status(Sm8750ChargeContract *, unsigned);\n'+key)
    dual = once(dual, 'payload = (cci >> 8) & 255u;', 'cci = route_change(c, cci);\n    payload = (cci >> 8) & 255u;')
    key = 'flags = sm8750_contract_u32(message); rdo = sm8750_contract_u32(message + 4);'
    dual = once(dual,key,key+'\n        if (drain_status(c, flags)) return 1;')
    dual = once(dual,'sm8750_contract_publish(c, now_ms); return 2;', 'return commit_selected(c, now_ms);')
    (out/'Y700Contract.h').write_text(dual)
    unit = additions.dual_source(out/'Dual.c')
    unit.write_text(dock_sleep.dual_source(unit.read_text(), idle=True))
    # Existing read-only generation; preserve licensing and origin metadata.
    for name in ('LICENSE','NOTICE'):
        shutil.copyfile(ROOT/name,out/name)
    shutil.copytree(ROOT/'LICENSES',out/'LICENSES')

def verify_upstream(system):
    if sp.check_output(['git','-C',system,'rev-parse','HEAD'],text=True).strip()!=SOURCE_TREE:
        raise ValueError('expected exact system 1.1.0 checkout')
    header = system/'drivers/soc/power/Sm8750Power/ChargeContract.h'
    if (sp.check_output(['git','-C',system,'status','--porcelain']) or
            sp.check_output(['git','-C',system,'hash-object',header],text=True).strip()!=sp.check_output(['git','-C',system,'rev-parse',SOURCE_TREE+':drivers/soc/power/Sm8750Power/ChargeContract.h'],text=True).strip() or
            header.read_text().count(NEW)!=1):
        raise ValueError('fixed OnePlus observer expression missing')

def run_model(out, result, *, prior=False):
    """Host PPM speaks wire GET/ACK to the generated FC y700_receive."""
    result.mkdir()
    owner = (out/'ErhaiPower.cpp').read_text()
    a = owner.index('static void connector(uint64_t now) {')
    b = owner.index('static void sample(uint64_t now) {',a)
    (result/'published.inc').write_text(owner[a:b])
    ppm = (CODEC/'tests/contract_host.cpp').read_text().split('static void protocol() {')[0]
    ppm = ppm.replace('sm8750_contract_receive(', 'y700_receive(')
    # No change to upstream PPM wire exchange logic, only invoke FC owner.
    ppm = ppm.replace('static void decoding() {','[[maybe_unused]] static void decoding() {')
    (result/'ppm.inc').write_text(ppm)
    env = os.environ.copy()
    # Honor sanitizer options if explicitly set; cloud ptrace disallows LSan.
    args = ['-O1','-Wall','-Wextra','-Werror','-fsanitize=address,undefined','-fno-sanitize-recover=all']
    link=[]
    if sys.platform.startswith('linux'):
        args += ['-fno-pie']; link += ['-no-pie']
    for inc in (out, result, DUAL, POWER, POWER/'protocol', CODEC, COMMON): args += ['-I',inc]
    cc,cxx=os.getenv('CC','cc'),os.getenv('CXX','c++')
    def call(*cmd): sp.run(cmd,check=True,env=env)
    call(cc,'-std=gnu11','-DMODEL',*args,'-c',out/'Dual.c','-o',result/'dual.o')
    call(cc,'-std=c11',*args,'-c',out/'BatteryBattmgr.c','-o',result/'battery.o')
    call(cxx,'-std=c++17',*args,HERE/'power_host.cpp',result/'dual.o',result/'battery.o',*link,'-o',result/'replay')
    failures=checks=0
    lanes={}
    for port in (1,2):
        for version in (0x110,0x200):
            for mode in ('source','source-swap','sink','pps','bad','nonpd'):
                lane=f'{port}/{version:x}/{mode}'
                cp=sp.run([result/'replay',str(port),str(version),mode],stdout=sp.PIPE,stderr=sp.STDOUT,env=env,timeout=30)
                (result/(lane.replace('/','-')+'.log')).write_bytes(cp.stdout)
                match=re.search(rb'checks=(\d+) failures=(\d+)\n$',cp.stdout)
                if not match or cp.returncode not in (0,1) or b'Sanitizer' in cp.stdout or b'runtime error:' in cp.stdout:
                    raise RuntimeError((lane,cp.returncode,cp.stdout.decode(errors='replace')))
                n,f=map(int,match.groups())
                if cp.returncode != bool(f) or f!=(3 if prior and mode in ('source','source-swap') else 0):
                    raise AssertionError((lane,cp.stdout.decode(errors='replace')))
                checks+=n;failures+=f
                lanes[lane]={'checks':n,'failures':f}
    return {'checks':checks,'failures':failures,'lanes':lanes}

def inventory(path):
    return {str(p.relative_to(path)):hashlib.sha256(p.read_bytes()).hexdigest()
            for p in sorted(path.rglob('*')) if p.is_file()}

def exercise(out, system, *, legacy=True):
    verify_upstream(system)
    out.mkdir()
    # The ordinary power lane must also produce and verify the FC ADSP caller overlay.
    sp.run([sys.executable,'-B',str(HERE.parent/'adsp/stage.py'),'--system',str(system),
            '--out',str(out/'adsp-source')],check=True)
    for label in ('prior','candidate'):
        stage(out/label,prior=(label=='prior'))
    old,new=inventory(out/'prior'),inventory(out/'candidate')
    diff={p for p in new if old.get(p)!=new[p]}
    if old.keys()!=new.keys() or diff!={'ChargeContract.h','Y700Contract.h'}:
        raise AssertionError('ordinary source patch touched other FC outputs')
    prev=run_model(out/'prior',out/'prior-test',prior=True)
    current=run_model(out/'candidate',out/'candidate-test')
    if legacy:
        power_candidate.exercise(out/'candidate',out/'tm100-regression')
    rec={'schema':'y700-fc-readonly-power-110-v1','origin':SOURCE,'reference':SOURCE_TREE,
         'prior':prev,'candidate':current,'source_sha256':new,
         'legacy_regression':bool(legacy),'target_or_device':'UNVERIFIED'}
    (out/'result.json').write_text(json.dumps(rec,indent=2,sort_keys=True)+'\n')
    print(f"PASS FC power codec: old failures {prev['failures']}/{prev['checks']}, new failures {current['failures']}/{current['checks']}; 24 lanes")

if __name__=='__main__':
    p=argparse.ArgumentParser(description=__doc__)
    p.add_argument('--system',required=True,type=Path)
    p.add_argument('--out',required=True,type=Path)
    a=p.parse_args(); exercise(a.out.resolve(),a.system.resolve())
