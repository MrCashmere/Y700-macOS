# SPDX-License-Identifier: LicenseRef-MITNC-1.0
"""Produce a non-inflating function inventory from fixed source and actual test receipts."""
import argparse
import ast
import hashlib
import json
from pathlib import Path
import re
import subprocess as sp
import tomllib

HERE=Path(__file__).resolve().parent
ROOT=HERE.parents[1]
PINS=tomllib.loads((HERE/'inputs.toml').read_text())
FC='7fd1e81b41c9795f7cb82776fdac843db0c66813'


def table(path,fields,rows):
    path.write_text('\t'.join(fields)+'\n'+'\n'.join('\t'.join(str(row.get(k,'') if row.get(k,'')!='' else '-') for k in fields) for row in rows)+'\n')


def generate(s,t,refs,out,compiler=None):
    for repo,k in [(s,'system'),(t,'turnipmetal')]:
        if sp.check_output(['git','-C',repo,'rev-parse','HEAD'],text=True).strip()!=PINS[k]['commit']:
            raise ValueError('wrong source pin')
    out.mkdir(parents=True,exist_ok=False)
    # Prove that every listed reference lane corresponds to the pinned source
    # recipe, not a made-up suite count. Later actual execution supersedes an
    # earlier result but history is retained in the same row.
    actual={}
    for f in refs:
        data=json.loads(f.read_bytes())
        if data['system']!=PINS['system']['commit'] or data['fc']!=FC:raise ValueError('reference pin mismatch')
        for r in data['rows']:
            key=(r['scope'],r['name'])
            if key not in actual:
                actual[key]=dict(r,history=[])
            if r['status'] in ('PASS','FAIL'):
                actual[key]['history'].append(r['status']+':'+str(r['exit'])+':'+str(r['sanitizer_lines']))
                actual[key].update({k:v for k,v in r.items() if k!='history'})
    scopes={'oneplus-reference':s,'fc-vendored-reference':ROOT/'y700-macos'}
    for scope,repo in scopes.items():
        plan=tomllib.loads((repo/'tests/host-tests.toml').read_text())['test']
        rows=[]
        for q in plan:
            r=actual[(scope,q['name'])]
            expect=hashlib.sha256(q['run'].encode()).hexdigest()
            if r['recipe_sha256']!=expect:raise ValueError('changed reference recipe '+q['name'])
            r['history']=','.join(r['history'])
            if r['status']=='NOT_RUN':
                needed=q.get('needs',[])
                if 'KERNEL_COLLECTION' in needed: r['reason']='BLOCKED: legal matching target kernel collection'
                elif 'METAL_SDK' in needed: r['reason']='BLOCKED: authorized target Apple SDK'
                elif 'BUILD' in needed: r['reason']='BLOCKED: actual target linked Metal build'
                elif q['name']=='gpu-a830-zap': r['reason']='BLOCKED: authentic GPU ZAP MBN; test explicitly reads device backup'
                elif q['name']=='platform-keystore': r['reason']='EXCLUDED: key-store/auth boundary unchanged'
                else: r['reason']='EXCLUDED: boot, identity, authorization, installer or system-image workflow; no deployment'
            rows.append(r)
        for n in range(0,len(rows),48):
            table(out/f'{scope}-{n//48+1}.tsv',['name','status','exit','sanitizer_lines','seconds','recipe_sha256','log_sha256','history','reason'],rows[n:n+48])
    # Device API conformance cases: these are *not* individual successes
    # inferred from the 399 compiled host shaders. No device cases executed.
    cases=[]
    for file in sorted((t/'tests/conformance/cases').glob('*.mm')):
        for i,line in enumerate(file.read_text().splitlines(),1):
            match=re.search(r'\bCASE\("([^"]+)"',line)
            if match:cases.append(dict(case=match[1],source=file.relative_to(t),line=i,
               status='NOT_RUN_DELIBERATE_FAULT' if match[1].startswith('fault.') else 'DEVICE_PENDING'))
    if len(cases)!=362:raise ValueError('unexpected case inventory')
    for n in range(0,len(cases),80):
        table(out/f'metal-api-device-{n//80+1}.tsv',['case','source','line','status'],cases[n:n+80])
    # Runtime capabilities are source declarations, not measured FC support.
    caps=[]
    source=t/'driver/Capabilities.mm'
    for i,line in enumerate(source.read_text().splitlines(),1):
        m=re.match(r'^- \(BOOL\)(\w+).*?\{\s*return\s+(.+?);\s*\}',line)
        method=re.match(r'^- \(BOOL\)(\w+)',line)
        if method:
            expr=m[2] if m else 'implementation spans more lines'
            status={'YES':'ADVERTISED','NO':'RETURN_NO'}.get(expr,'CONDITIONAL_OR_QUERY')
            caps.append(dict(method=method[1],line=i,expression=expr,upstream=status,fc='DRIVER_CONTRACT_PENDING'))
    if len(caps)!=91:raise ValueError('changed capability source inventory')
    table(out/'metal-capabilities.tsv',['method','line','expression','upstream','fc'],caps)
    # Name every real AIR test. Earlier exact-pin lane ran all 192; only a
    # fresh verbose log may be labelled as individually observed this run.
    named={}
    for file in sorted((t/'tests/compiler').glob('test_*.py')):
        for cls in ast.parse(file.read_text()).body:
            if not isinstance(cls,ast.ClassDef):continue
            for method in cls.body:
                if isinstance(method,ast.FunctionDef) and method.name.startswith('test_'):
                    n=f'{file.stem}.{cls.name}.{method.name}'
                    named[n]={'test':n,'source':file.relative_to(t),'line':method.lineno,'status':'PREVIOUS_EXACT_PIN_AGGREGATE_PASS'}
    if len(named)!=192:raise ValueError('changed AIR test count')
    if compiler:
        transcript=compiler.read_text()
        found=set(); current=None
        for line in transcript.splitlines():
            m=re.match(r'^test_\w+ \(([^)]+)\)',line)
            if m:
                if current is not None: raise ValueError('compiler test missing its result')
                current=m[1]
            if current is not None and line.rstrip().endswith('... ok'):
                if current in found: raise ValueError('duplicate compiler receipt')
                found.add(current);current=None
        if current is not None: raise ValueError('incomplete compiler receipt')
        if set(named)!=found or not re.search(r'^Ran 192 tests in [0-9.]+s$',transcript,re.M) or not re.search(r'^OK\s*$',transcript,re.M):
            raise ValueError('incomplete individual AIR report')
        for row in named.values():row['status']='PASS_VERBOSE'
    for n in range(0,len(named),70):
        table(out/f'air-compiler-{n//70+1}.tsv',['test','source','line','status'],list(named.values())[n:n+70])
    backend=(t/'tests/backend/backend_test.cpp').read_text()
    main=backend[backend.index('int main('):]
    called=[]
    for i,line in enumerate(main.splitlines(), backend[:backend.index('int main(')].count('\n')+1):
        m=re.match(r'^    (\w+)\((queue|)\);$',line)
        if m and re.search(r'^static void '+m[1]+r'\(',backend,re.M):
            called.append({'function':m[1],'main_line':i,'status':'PREVIOUS_NATIVE_BACKEND_PASS'})
    table(out/'native-backend-functions.tsv',['function','main_line','status'],called)
    summary={'source':PINS['system']['commit'],'turnipmetal':PINS['turnipmetal']['commit'],'reference':{k:sum(r['status']==k for r in actual.values()) for k in ('PASS','FAIL','NOT_RUN')},
             'device_cases_inventory_not_execution':len(cases),'upstream_bool_capability_methods':len(caps),'backend_function_calls_inventory':len(called),'compiler_inventory':len(named),'compiler_individual_verbose':bool(compiler)}
    (out/'summary.json').write_text(json.dumps(summary,indent=2)+'\n')
    print(summary)


if __name__=='__main__':
    p=argparse.ArgumentParser(description=__doc__)
    p.add_argument('--system',type=Path,required=True);p.add_argument('--turnipmetal',type=Path,required=True)
    p.add_argument('--references',type=Path,nargs='+',required=True);p.add_argument('--out',type=Path,required=True)
    p.add_argument('--compiler-log',type=Path)
    a=p.parse_args();generate(a.system,a.turnipmetal,a.references,a.out,a.compiler_log)
