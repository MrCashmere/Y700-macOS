# SPDX-License-Identifier: LicenseRef-MITNC-1.1
"""Y700 FC main 1.3.0 source-only validation. Nothing is installed, connected or flashed."""
import argparse
import json
import math
import os
import platform
import subprocess
import sys
from pathlib import Path
import stage

LANES=(('gpu',1511),('display',2011),('peripherals',2511),('systems',3011))

def inputs(a):
    m=a.mesa.resolve()
    return (a.system.resolve(),a.graphics.resolve(),m,
            (a.legacy or Path(os.environ.get('Y700_TM130_LEGACY',m.parent/'legacy'))).resolve(),
            (a.elden or Path(os.environ.get('Y700_ELDEN_SOURCE',m.parent/'elden'))).resolve())

def equal_json(a,b):
    # JSON has one number kind, but a boolean is never a number. An overflowing
    # exponent can become inf without calling json.loads(parse_constant=...).
    if type(a) in (int,float) and type(b) in (int,float):
        return all(type(x) is int or math.isfinite(x) for x in (a,b)) and a==b
    if type(a) is not type(b):return False
    if isinstance(a,dict):return a.keys()==b.keys() and all(equal_json(a[k],b[k]) for k in a)
    if isinstance(a,list):return len(a)==len(b) and all(equal_json(x,y) for x,y in zip(a,b))
    return a==b

def oracle_controls():
    checks=[(False,0,False),(True,1.0,False),([False],[0.0],False),
            ({'x':1},{'x':True},False),({'x':[4]},{'x':[4.0]},True),
            (None,False,False),({'x':1},{'y':1},False),([0],[],False),
            (2**64-1,float(2**64-1),False),(-0.0,0,True),
            (float('inf'),float('inf'),False),(float('nan'),float('nan'),False)]
    if any(equal_json(a,b) != want for a,b,want in checks):raise ValueError('JSON oracle control failed')

def read_rows(path,name,start):
    def keys(pairs):
        result={}
        for k,v in pairs:
            if k in result:raise ValueError('duplicate evidence key: '+k)
            result[k]=v
        return result
    raw=path.read_text().splitlines()
    rows=[json.loads(line,object_pairs_hook=keys,parse_constant=lambda x: (_ for _ in ()).throw(ValueError(x))) for line in raw]
    if len(rows)!=500 or [r.get('round') for r in rows]!=list(range(start,start+500)):raise ValueError('incomplete '+name)
    for row in rows:
        if (not isinstance(row.get('name'),str) or not row['name'].strip() or row.get('status')!='PASS'
            or not {'expected','actual'}<=row.keys() or not equal_json(row['expected'],row['actual'])):
            raise ValueError('invalid oracle/result for '+str(row.get('round')))
    if len({r['name'] for r in rows})!=500:raise ValueError('duplicate scenario')
    return rows

def run(a):
    s,g,m,l,e=inputs(a);o=a.out.resolve()
    stage.fresh(a.out,(stage.ROOT,s,g,m,l,e))
    if a.action=='stage':
        r=stage.stage(s,g,m,l,e,o)
        print(f"TM130 ABI3 source: {len(r['patches'])} Mesa patches applied; no target or image.")
        return
    oracle_controls()  # Independent positive/negative controls, never part of the 2,000.
    o.mkdir(parents=True);staged=o/'stage';rec=stage.stage(s,g,m,l,e,staged)
    env={**stage.ENV,'Y700_TM130_LEGACY':str(l),'Y700_ELDEN_SOURCE':str(e)}
    rows=[];receipts={}
    for name,base in LANES:
        script=stage.HERE/name/'run.py';out=o/name
        args=['--graphics',staged/'graphics'] if name=='gpu' else ['--system',s]
        args+=[ '--out',out ]
        log=o/(name+'.log')
        with log.open('wb') as f:
            p=subprocess.run([sys.executable,'-Bu',script,*args],env=env,stdout=f,stderr=subprocess.STDOUT)
        if p.returncode:
            print(log.read_text(errors='replace')[-3500:],file=sys.stderr)
            raise RuntimeError(f'{name} failed ({p.returncode}); log: {log}')
        new=read_rows(out/'rounds.jsonl',name,base)
        rows.extend(new);receipts[name]={'start':base,'end':base+499,'rows_sha256':stage.digest(out/'rounds.jsonl'),'log_sha256':stage.digest(log)}
        print(f'{name}: {len(new)} cases passed',flush=True)
    if len({r['name'] for r in rows})!=2000:raise ValueError('duplicate names across lanes')
    if any(stage.digest(staged/f)!=h for f,h in rec['files'].items()):raise ValueError('stage changed during replay')
    stage.check(stage.ROOT,rec['stage_commit']); stage.pair(s,g)
    with (o/'rounds.jsonl').open('w') as f:
        for row in rows:f.write(json.dumps(row,sort_keys=True,ensure_ascii=False,separators=(',',':'),allow_nan=False)+'\n')
    receipt={'count':len(rows),'range':[1511,3510],'scope':'distinct offline host scenarios, not full builds or hardware runs',
        'rounds_sha256':stage.digest(o/'rounds.jsonl'),'stage_receipt_sha256':stage.digest(staged/'stage.json'),
        'lanes':receipts,'host':platform.platform(),'python':platform.python_version(),
        'git':subprocess.check_output(['git','--version'],text=True).strip(),
        'cxx':subprocess.check_output([os.environ.get('CXX','c++'),'--version'],text=True).splitlines()[0],
        **{k:rec[k] for k in ('stage_commit','source_tree','system','graphics','mesa','abi','llvm','board_inputs')}}
    stage.dump(o/'verification.json',receipt)
    print('R1511–R3510: 2000/2000 independent host inputs; Apple target and FC hardware NOT run.')

def main():
    args=sys.argv[1:]
    delegates={k:stage.HERE/k/'run.py' for k,_ in LANES}
    delegates['air']=stage.HERE/'air.py'
    delegates['board']=stage.HERE/'board/run.py'
    if args and args[0] in delegates:
        raise SystemExit(subprocess.call([sys.executable,'-B',delegates[args[0]],*args[1:]]))
    ap=argparse.ArgumentParser(description=__doc__,epilog="Independent host lanes: gpu, display, peripherals, systems. G130: --tm130 air --help. For historical gates use --tm120.")
    ap.add_argument('action',choices=('stage','bugs'))
    for key in ('system','graphics','mesa','out'):ap.add_argument('--'+key,type=Path,required=True)
    ap.add_argument('--legacy',type=Path,help='old public FC source input (default sibling of mesa: legacy)')
    ap.add_argument('--elden',type=Path,help='fixed public Elden source (default sibling of mesa: elden)')
    run(ap.parse_args(args))

if __name__=='__main__':main()
