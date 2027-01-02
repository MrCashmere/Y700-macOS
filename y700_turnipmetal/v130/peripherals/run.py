# SPDX-License-Identifier: LicenseRef-MITNC-1.1
"""Host-only 500 new FC media scenarios. Run actual FC source, not hardware."""
from pathlib import Path
import argparse, json, subprocess as sp, os, sys, hashlib, tomllib, re
import stage
HERE=Path(__file__).resolve().parent
def run(system,out):
    v=stage.stage_fc(system,out)
    root=v.parents[2]
    # Use the same board-pin verification and libcrypto host-only compatibility
    # header already used by the FC repository's video-zerocopy entry.
    manifest=tomllib.loads((root/'tests/host-tests.toml').read_text())['test']
    recipe,=[x['run'] for x in manifest if x['name']=='video-zerocopy']
    prefix=recipe.split('mkdir -p "$OUT/enc_stubs/IOKit"')[0]
    build=out/'host-build';build.mkdir()
    env={**os.environ,'OUT':str(build),'PYTHONDONTWRITEBYTECODE':'1'}
    for key in ('ASAN_OPTIONS','UBSAN_OPTIONS'):
        env[key]=':'.join(v for v in (env.get(key,''),'halt_on_error=1') if v)
    sp.run(['bash','-eo','pipefail','-c',prefix],cwd=root,env=env,check=True)
    cxx='c++';flags=['-std=c++17','-O1','-Wall','-Wextra','-fsanitize=address,undefined','-fno-sanitize-recover=all','-no-pie']
    inc=['-I'+str(p) for p in (v,v/'vt',build/'host',build,root/'drivers/common/mdt',root/'drivers/common/scm',root/'drivers/common/include')]
    rows=[]
    for name,src,libraries in [('stream-rounds',HERE/'stream-rounds.cpp',['-lcrypto']),('notices',HERE/'notices.cpp',[])]:
        bin=build/name;command=[cxx,*flags,*inc,str(src),*libraries,'-o',str(bin)]
        with (build/(name+'.compile.log')).open('w') as log:
            sp.run(command,stdout=log,stderr=sp.STDOUT,check=True,env=env)
        execenv={**env}
        proc=sp.run([str(bin)],capture_output=True,text=True,env=execenv,timeout=300)
        (out/(name+'.log')).write_text(proc.stdout+proc.stderr)
        data=[json.loads(line) for line in proc.stdout.splitlines() if line.startswith('{"round"')]
        rows.extend(data)
        if proc.returncode or any(x['status']!='PASS' or x['expected']!=x['actual'] for x in data) or re.search(r'ERROR: .*Sanitizer|runtime error:|FAIL line',proc.stdout+proc.stderr):
            raise ValueError(name+' failed, see '+str(out/(name+'.log')))
    if [x['round'] for x in rows]!=list(range(2511,3011)) or len({x['name'] for x in rows})!=500:
        raise ValueError('expected 500 unique and contiguous results')
    f=out/'rounds.jsonl';f.write_text(''.join(json.dumps(row,sort_keys=True)+'\n' for row in rows))
    receipt={'count':len(rows),'sha256':hashlib.sha256(f.read_bytes()).hexdigest(),'system':stage.S,
         'cxx':sp.check_output([cxx,'--version']).decode().splitlines()[0],'sanitizers':'ASan+UBSan','ASAN_OPTIONS':env['ASAN_OPTIONS'],'UBSAN_OPTIONS':env['UBSAN_OPTIONS'],
         'scope':'FC source staged host simulation only; target NOT BUILT; hardware NOT RUN'}
    (out/'receipt.json').write_text(json.dumps(receipt,indent=2)+'\n')
    print(json.dumps(receipt))
if __name__=='__main__':
    p=argparse.ArgumentParser(description=__doc__);p.add_argument('--system',required=True,type=Path);p.add_argument('--out',required=True,type=Path)
    a=p.parse_args();run(a.system.resolve(),a.out.resolve())
