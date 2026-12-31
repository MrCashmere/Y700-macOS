# SPDX-License-Identifier: LicenseRef-MITNC-1.1
"""Build and run the real, pinned G120 LLVM/AIR + software Vulkan suite. Never native GPU evidence."""
import ast,hashlib,json,os,platform,subprocess as sp,sys,unittest
from pathlib import Path
import stage
def ids(t):
    return sorted(f'{p.stem}.{c.name}.{f.name}' for p in t.glob('test_*.py') for c in ast.parse(p.read_bytes()).body if isinstance(c,ast.ClassDef) for f in c.body if isinstance(f,ast.FunctionDef) and f.name.startswith('test_'))
def flatten(s):
    for t in s:
        if isinstance(t,unittest.TestSuite):yield from flatten(t)
        else:yield t
TIMED=frozenset(('test_builtins.Builtins.test_loops_that_hand_values_round_compile_as_fast_as_others',
                 'test_memory.Addresses.test_out_of_loops_compile_as_fast_as_others',
                 'test_stages.Branches.test_without_an_else_compile_as_fast_as_with_one'))
def accepted(r):
    return r.testsRun==1 and r.wasSuccessful() and not r.skipped and not r.expectedFailures and not r.unexpectedSuccesses
def fresh(directory,name):
    if name not in TIMED:raise ValueError('not a declared CPU timing case')
    sys.path.insert(0,str(directory));t=unittest.defaultTestLoader.loadTestsFromName(name)
    if [v.id() for v in flatten(t)]!=[name]:raise ValueError('wrong timed test')
    return accepted(unittest.TextTestRunner(stream=sys.stdout,verbosity=2).run(t))
def collect(directory,build,out):
    names=ids(directory)
    actual_timed={f'{p.stem}.{c.name}.{f.name}' for p in directory.glob('test_*.py') for c in ast.parse(p.read_bytes()).body if isinstance(c,ast.ClassDef) for f in c.body if isinstance(f,ast.FunctionDef) and f.name.startswith('test_') and any(isinstance(call,ast.Call) and isinstance(call.func,ast.Attribute) and isinstance(call.func.value,ast.Name) and (call.func.value.id,call.func.attr)==('time','process_time') for call in ast.walk(f))}
    if actual_timed!=TIMED:raise ValueError('process-wide CPU timing cases differ from fixed inventory')
    if len(names)!=271 or len(set(names))!=271:raise ValueError('wrong source inventory')
    os.environ['METAL_COMPILER_LAB']=str(build);sys.path.insert(0,str(directory))
    discovered={t.id():t for t in flatten(unittest.defaultTestLoader.discover(str(directory),pattern='test_*.py'))}
    if set(discovered)!=set(names):raise ValueError('test inventory did not load: '+str(set(names)^set(discovered)))
    rows=[]
    for idx,name in enumerate(names,740):
        p=out/f'R{idx}.log'
        with p.open('w') as log:
            if name in TIMED:
                # process_time() includes all threads in a process. No software-GPU worker from a preceding
                # method belongs in a compiler CPU benchmark. This is scheduled once before any outcome;
                # do not retry or change the upstream method, sample count, clock or threshold.
                print('Fresh measurement process (predeclared once; original timing assertion).',file=log,flush=True)
                good=sp.run([sys.executable,'-B',__file__,'--timed',directory,name],cwd=directory,stdout=log,stderr=sp.STDOUT,timeout=120).returncode==0
            else:good=accepted(unittest.TextTestRunner(stream=log,verbosity=2).run(discovered[name]))
        rows.append({'round':idx,'name':name,'scope':'G120 AIR / LLVM + host software Vulkan','status':'PASS' if good else 'FAIL','log_sha256':stage.digest(p)})
        print(f'R{idx} {rows[-1]["status"]} {name}',flush=True)
    (out/'air-rows.json').write_text(json.dumps(rows,indent=2)+'\n')
    if not all(r['status']=='PASS' for r in rows):raise ValueError('one or more actual G120 AIR cases did not pass')
def main(a,staged=None):
    s,g,m,out=(getattr(a,k).resolve() for k in ('system','graphics','mesa','out'))
    if out.exists() or any(out.is_relative_to(p) for p in (s,g,m,stage.ROOT)):raise ValueError('need new output outside sources')
    llvm=a.llvm.resolve();out.mkdir(parents=True);cfg=llvm/'bin/llvm-config';ass=llvm/'bin/llvm-as'
    version=sp.check_output([cfg,'--version'],text=True).strip()
    if version!='21.1.8' or not (llvm/'lib/libLLVMCore.a').is_file():raise ValueError('need official LLVM 21.1.8 including static archives')
    rev=stage.git(stage.ROOT,'rev-parse','HEAD').decode().strip();stage.lock(stage.ROOT,rev)
    if staged is None:
        staged=out/'stage';record=stage.stage(s,g,m,staged)
    else:
        record=json.loads((staged/'stage.json').read_bytes())
        if (record['commit'],record['graphics'],record['mesa'],record['system'])!=(rev,stage.G,stage.M,stage.S):raise ValueError('stage receipt mismatch')
        if any(stage.digest(staged/f)!=h for f,h in record['files'].items()):raise ValueError('stage source changed')
    d=staged/'graphics/tests/compiler';b=out/'build-output'
    env={**stage.ENV,'LLVM':str(llvm),'LLVM_AS':str(ass),'PATH':str(llvm/'bin')+os.pathsep+os.environ['PATH'],'METAL_COMPILER_LAB':str(b)}
    with (out/'build.log').open('wb') as f:sp.run([sys.executable,'-B',d/'build.py',m,llvm,b],cwd=d,env=env,check=True,stdout=f,stderr=sp.STDOUT,timeout=4800)
    sp.run([sys.executable,'-B',__file__,'--collect',d,b,out],cwd=d,env=env,check=True,timeout=2400)
    rows=json.loads((out/'air-rows.json').read_bytes())
    if len(rows)!=271 or len({r['name'] for r in rows})!=271 or any(stage.digest(out/f'R{r["round"]}.log')!=r['log_sha256'] for r in rows):raise ValueError('AIR row receipt mismatch')
    data={'rounds':rows,'count':len(rows),'stage_commit':rev,'tree':record['tree'],'system':stage.S,'graphics':stage.G,'mesa':stage.M,'llvm':version,'host':platform.machine(),'compiler_sha256':stage.digest(b/'compiler.so'),'gpu_sha256':stage.digest(b/'gpu.so'),'build_log_sha256':stage.digest(out/'build.log'),'hardware':'NOT RUN'}
    (out/'air.json').write_text(json.dumps(data,indent=2)+'\n');stage.lock(stage.ROOT,rev)
if __name__=='__main__':
    if sys.argv[1]=='--collect':collect(*map(Path,sys.argv[2:]))
    elif sys.argv[1]=='--timed':sys.exit(not fresh(Path(sys.argv[2]),sys.argv[3]))
    else:raise ValueError('unknown internal audit action')
