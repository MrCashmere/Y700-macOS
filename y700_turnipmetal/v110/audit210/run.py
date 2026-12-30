#!/usr/bin/env python3
# SPDX-License-Identifier: LicenseRef-MITNC-1.1
"""R111–R210: independent host contracts. Requires this exact revision's full stage."""
import argparse
import hashlib
import json
import os
from pathlib import Path
import subprocess
import sys

HERE = Path(__file__).resolve().parent
V110 = HERE.parent
ROOT = V110.parents[1]
sys.path.insert(0, str(V110 / 'ci'))
import host

GROUPS = (('pixel', 111), ('gpu', 131), ('media', 151), ('peripheral', 171), ('io', 191))
META = ('source', 'title', 'cases', 'oracle')


def sha(path):
    with path.open('rb') as f: return hashlib.file_digest(f, 'sha256').hexdigest()


def revision():
    if host.git(ROOT, 'status', '--porcelain', '--untracked-files=all', '--ignore-submodules=none'):
        raise ValueError('R111–210 requires a clean source checkout')
    return {'commit': host.git(ROOT, 'rev-parse', 'HEAD'),
            'tree': host.git(ROOT, 'rev-parse', 'HEAD^{tree}')}


def validate_rows(rows, first, known):
    if not isinstance(rows, list) or len(rows) != 20:
        raise ValueError(f'expected twenty separately numbered contracts from R{first}')
    ids = set()
    for row in rows:
        key = row.get('id')
        if type(key) is not int or key not in range(first, first+20) or key in ids:
            raise ValueError(f'bad round id: {key}')
        ids.add(key)
        if any(not isinstance(row.get(k), str) or not row[k].strip() for k in META):
            raise ValueError(f'empty evidence or contract description at R{key}')
        if row['title'] in known: raise ValueError('duplicate contract title: '+row['title'])
        known.add(row['title'])
        n, m, state = row.get('checks'), row.get('mismatches'), row.get('status')
        if type(n) is not int or type(m) is not int or not 0 <= m <= n:
            raise ValueError(f'inconsistent counts at R{key}')
        if not ((state == 'PASS' and n > 0 and m == 0) or
                (state == 'FAIL' and n > 0 and m > 0) or
                (state == 'BLOCKED' and n == m == 0)):
            raise ValueError(f'inconsistent status at R{key}')


def save(out, data):
    tmp = out / 'verification.tmp'
    tmp.write_text(json.dumps(data, sort_keys=True, ensure_ascii=False, indent=2)+'\n')
    tmp.replace(out / 'verification.json')


def main():
    p = argparse.ArgumentParser(description=__doc__)
    for key in ('stage', 'inputs', 'out'): p.add_argument('--'+key, type=Path, required=True)
    a = p.parse_args()
    stage, inp = a.stage.resolve(strict=True), a.inputs.resolve(strict=True)
    paths = {key: (inp/key).resolve(strict=True) for key in host.PINS}
    out = host.new_out(a.out, (stage, inp, *paths.values()))
    ref = revision()
    full = stage / 'verification.json'
    data = host.receipt(full, ref)
    host.verify_inputs(paths)
    out.mkdir(parents=True)
    result = {'schema':1,'board':'TB322FC','scope':'public source/CPU host simulation, not device or release',
              'downstream':ref,'source_inputs':data['source_inputs'],'full_receipt_sha256':sha(full),
              'toolchain':data['toolchain'],'full_lane_log_sha256':{k:v['log_sha256'] for k,v in
              data['lanes'].items() if 'log_sha256' in v},'groups':{},'rounds':[],
              'device_or_target':'NOT RUN','package':'NONE'}
    save(out, result)
    seen = set()
    for group, first in GROUPS:
        gd = out/group
        entry = HERE/group/'run.py'
        log = out/(group+'.log')
        with log.open('wb') as f:
            proc = subprocess.run([sys.executable,'-B',str(entry),'--stage',str(stage),'--inputs',str(inp),
                                   '--out',str(gd)],env=dict(os.environ,GIT_NO_LAZY_FETCH='1',
                                    GIT_ALLOW_PROTOCOL='',PYTHONDONTWRITEBYTECODE='1'),
                                   cwd=ROOT,stdout=f,stderr=subprocess.STDOUT,timeout=1200)
        receipt=gd/'result.json'
        result['groups'][group] = {'entry_sha256':sha(entry),'execution_log_sha256':sha(log),
                                    'exit':proc.returncode}
        save(out,result)
        if proc.returncode or not receipt.is_file(): raise ValueError(f'{group} did not finish; see {log}')
        payload=json.loads(receipt.read_text())
        rows=payload.get('rounds')
        validate_rows(rows,first,seen)
        if 'stage_receipt_sha256' in payload and payload['stage_receipt_sha256']!=result['full_receipt_sha256']:
            raise ValueError(f'{group}: stage changed')
        if 'source_head' in payload and payload['source_head']!=ref['commit']:
            raise ValueError(f'{group}: wrong downstream source')
        logs={str(f.relative_to(gd)):sha(f) for f in sorted(gd.rglob('*.log')) if f.is_file()}
        if group=='media':
            # The C++ depfile is a raw compiler record, not a .log file.
            # Require it separately rather than omitting its actual checksum.
            depfile=gd/'dependencies.d'
            logs['dependencies.d']=sha(depfile)
            if set(payload['logs_sha256'])!={'probe.log','compile.log','dependencies.d'} or any(
                    logs.get(k)!=v for k,v in payload['logs_sha256'].items()):
                raise ValueError('media aggregate runtime/compiler/dependency record mismatch')
        else:
            for row in rows:
                name=({'peripheral':str(row['id'])+'.log','gpu':'candidate/R'+str(row['id'])+'.log'}
                      .get(group,'R'+str(row['id'])+'.log'))
                if logs.get(name)!=row['log_sha256']: raise ValueError('wrong round log '+name)
            if group=='gpu' and rows[-1]['old_exact_replay']['log_sha256']!=logs.get('baseline/R150.log'):
                raise ValueError('wrong R150 historical comparison')
        result['groups'][group]['raw_log_sha256']=logs
        result['groups'][group]['result_sha256']=sha(receipt)
        result['rounds'].extend(sorted(rows,key=lambda x:x['id']))
        save(out,result)
        print(f"{group} R{first}–R{first+19}: "+', '.join(f"{k}={sum(r['status']==k for r in rows)}" for k in ('PASS','FAIL','BLOCKED')),flush=True)
    if revision()!=ref or sha(full)!=result['full_receipt_sha256']:
        raise ValueError('checkout/full receipt changed during audit')
    host.receipt(full,ref)
    if [r['id'] for r in result['rounds']]!=list(range(111,211)):
        raise ValueError('incomplete or reordered final evidence')
    tally={k:sum(r['status']==k for r in result['rounds']) for k in ('PASS','FAIL','BLOCKED')}
    result.update(tally=tally,checks=sum(r['checks'] for r in result['rounds']),
                  mismatches=sum(r['mismatches'] for r in result['rounds']))
    save(out,result)
    print('R111–R210',tally,'NOT DEVICE EVIDENCE')
    return 0 if tally['PASS']==100 else 2

if __name__=='__main__': sys.exit(main())
