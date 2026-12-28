# SPDX-License-Identifier: LicenseRef-MITNC-1.0
"""Non-production repairs to two obsolete FC legacy host fixtures."""
import argparse
import json
import os
from pathlib import Path
import subprocess as sp
import tomllib
import strictlog

ROOT=Path(__file__).resolve().parents[2]
BASE='7fd1e81b41c9795f7cb82776fdac843db0c66813'


def edit(s,a,b):
    if s.count(a)!=1:raise ValueError('unexpected fixed fixture')
    return s.replace(a,b)


def exercise(out):
    out.mkdir(parents=True,exist_ok=False)
    checkout=out/'checkout'
    sp.run(['git','-C',ROOT,'worktree','add','--detach',checkout,BASE],check=True,stdout=sp.DEVNULL)
    src=checkout/'y700-macos'
    p=src/'tests/turnip/test_error_contract.cpp'
    s=p.read_text()
    for literal in ('static inline int u_cnd_monotonic_wait(','static inline void rb_tree_init('):
        s=edit(s,literal,'[[maybe_unused]] '+literal)
    p.write_text(s)
    p=src/'tests/turnip/test_builtin_shader_pack.py';s=p.read_text()
    # graphics_versions() now reads the actual hash_paths helper. Keep the
    # cache IO mocks, but do not replace hashing with a dummy result.
    s=edit(s,"            cache = {'resolve': lambda _: output, 'restore_tree': restore_tree, 'store_tree': mock.Mock()}",
        "            cache = {'resolve': lambda _: output, 'restore_tree': restore_tree, 'store_tree': mock.Mock(),\n"
        "                     'hash_paths': BUILD.product_cache_tools()['hash_paths']}")
    p.write_text(s)
    results={}
    for name in ('turnip-error-contract','turnip-builtin-shader-pack'):
        q,=[x['run'] for x in tomllib.loads((src/'tests/host-tests.toml').read_text())['test'] if x['name']==name]
        build=out/name;build.mkdir()
        result=strictlog.execute(['bash','-eo','pipefail','-c',q],out/(name+'.log'),cwd=src,
            env=dict(os.environ,OUT=str(build),GIT_ALLOW_PROTOCOL='file',PYTHONDONTWRITEBYTECODE='1'),timeout=420)
        results[name]=result;print(name,result,flush=True)
        (out/'result.json').write_text(json.dumps(results,indent=2)+'\n')
    if any(x['status']!='PASS' for x in results.values()):raise RuntimeError('legacy fixture failure; never edit main or candidate hardware')
if __name__=='__main__':
    p=argparse.ArgumentParser(description=__doc__);p.add_argument('--out',type=Path,required=True)
    a=p.parse_args();exercise(a.out.resolve())
