# SPDX-License-Identifier: LicenseRef-MITNC-1.1
"""Build & run the distinct fixed G130 AIR methods on Mesa software Vulkan, outside the 2,000 cases."""
import argparse
import ast
import hashlib
import json
import os
from pathlib import Path
import subprocess as sp
import sys
import unittest
import stage

TIMED = {
 'test_builtins.Builtins.test_loops_that_hand_values_round_compile_as_fast_as_others',
 'test_memory.Addresses.test_out_of_loops_compile_as_fast_as_others',
 'test_stages.Branches.test_without_an_else_compile_as_fast_as_with_one',
}
def methods(d):
    found=[];timed=set()
    for p in sorted(d.glob('test_*.py')):
        for c in ast.parse(p.read_bytes()).body:
            if not isinstance(c,ast.ClassDef):continue
            for fn in c.body:
                if not isinstance(fn,ast.FunctionDef) or not fn.name.startswith('test_'):continue
                key=f'{p.stem}.{c.name}.{fn.name}';found.append(key)
                if any(isinstance(n,ast.Attribute) and n.attr=='process_time' for n in ast.walk(fn)):timed.add(key)
    if timed!=TIMED or len(found)!=285 or len(set(found))!=285:raise ValueError('not the fixed G130 AIR inventory')
    return sorted(found)
def execute(test, stream):
    r=unittest.TextTestRunner(stream=stream,verbosity=2).run(test)
    return r.testsRun==1 and r.wasSuccessful() and not (r.skipped or r.expectedFailures or r.unexpectedSuccesses)
def collect(d,o,build):
    d=d.resolve();sys.path.insert(0,str(d))
    os.environ['METAL_COMPILER_LAB']=str(build)
    names=methods(d);rows=[]
    for name in names:
        p=o/(name+'.log')
        with p.open('w') as f:
            if name in TIMED:
                success=sp.run([sys.executable,'-B',__file__,'_timed',str(d),name],cwd=d,stdout=f,stderr=sp.STDOUT,timeout=180).returncode==0
            else:success=execute(unittest.defaultTestLoader.loadTestsFromName(name),f)
        rows.append({'name':name,'status':'PASS' if success else 'FAIL','log_sha256':stage.digest(p)})
        print(rows[-1]['status'],name,flush=True)
    stage.dump(o/'methods.json',rows)
    if not all(x['status']=='PASS' for x in rows):raise ValueError('one or more unmodified compiler methods failed; see methods.json')
def main():
    ap=argparse.ArgumentParser(description=__doc__)
    for name in ('stage','mesa','llvm','out'):ap.add_argument('--'+name,type=Path,required=True)
    a=ap.parse_args();s,m,l,o=(getattr(a,k).resolve() for k in ('stage','mesa','llvm','out'))
    stage.fresh(a.out,(stage.ROOT,s,m,l))
    ver=sp.check_output([l/'bin/llvm-config','--version'],text=True).strip()
    if ver!='21.1.8' or not (l/'lib/libLLVMCore.a').is_file():raise ValueError('LLVM 21.1.8 developer prefix required')
    rev=stage.text(stage.ROOT,'rev-parse','HEAD^{commit}');stage.check(stage.ROOT,rev)
    receipt=json.loads((s/'stage.json').read_text())
    if (rev,stage.S,stage.G,stage.M)!=(receipt['stage_commit'],receipt['system'],receipt['graphics'],receipt['mesa']):raise ValueError('stage source mismatch')
    if stage.text(m,'rev-parse',stage.M+'^{commit}')!=stage.M:raise ValueError('missing Mesa source')
    if any(stage.digest(s/f)!=h for f,h in receipt['files'].items()):raise ValueError('source changed after staging')
    d=s/'graphics/tests/compiler';o.mkdir(parents=True);b=o/'build'
    env={**stage.ENV,'LLVM':str(l),'LLVM_AS':str(l/'bin/llvm-as'),'PATH':str(l/'bin')+os.pathsep+os.environ['PATH'],
         'METAL_COMPILER_LAB':str(b)}
    with (o/'build.log').open('wb') as f:
        sp.run([sys.executable,'-Bu',d/'build.py',m,l,b],cwd=d,env=env,check=True,stdout=f,stderr=sp.STDOUT,timeout=5400)
    sp.run([sys.executable,'-B',__file__,'_collect',d,o,b],cwd=d,env=env,check=True,timeout=3600)
    stage.dump(o/'air.json',{'system':stage.S,'graphics':stage.G,'mesa':stage.M,'source':rev,'llvm':ver,'cases':285,
        'methods_sha256':stage.digest(o/'methods.json'),'compiler_sha256':stage.digest(b/'compiler.so'),'gpu_sha256':stage.digest(b/'gpu.so'),
        'scope':'G130 software Vulkan/LLVM; not Y700 hardware performance'})
if __name__=='__main__':
    if sys.argv[1:2]==['_timed']:
        sys.path.insert(0,sys.argv[2])
        if sys.argv[3] not in TIMED:raise ValueError('undeclared timed case')
        sys.exit(not execute(unittest.defaultTestLoader.loadTestsFromName(sys.argv[3]),sys.stdout))
    elif sys.argv[1:2]==['_collect']:collect(*map(Path,sys.argv[2:]))
    else:main()
