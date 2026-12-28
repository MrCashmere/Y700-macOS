# SPDX-License-Identifier: LicenseRef-MITNC-1.0
"""Correct a fixed upstream C++ constant-expression definition and rerun its real display host test.
This is the OnePlus reference only; the FC candidate uses its own tested panel and DP path.
"""
import io
import json
import os
from pathlib import Path
import subprocess as sp
import tarfile
import tomllib
import strictlog

PINS=tomllib.loads((Path(__file__).with_name('inputs.toml')).read_text())
OLD='  constexpr uint32_t kMuxWord = 48, kSsmDelay = 4 * (c.kBpc + 3) + kMuxWord - 1, kOutputBits = 64;'
NEW='  constexpr uint32_t kMuxWord = 48, kOutputBits = 64;\n  const uint32_t kSsmDelay = 4 * (c.kBpc + 3) + kMuxWord - 1;'


def exercise(system,turnip,out):
    out.mkdir(parents=True,exist_ok=False)
    pin=PINS['system']['commit']
    if sp.check_output(['git','-C',system,'rev-parse','HEAD'],text=True).strip()!=pin:raise ValueError('wrong system pin')
    if sp.check_output(['git','-C',turnip,'rev-parse','HEAD'],text=True).strip()!=PINS['turnipmetal']['commit']:raise ValueError('wrong TM pin')
    source=out/'src';source.mkdir()
    data=sp.check_output(['git','-C',system,'archive',pin,'--','drivers/soc/display','drivers/soc/gpu',
        'drivers/common/include','drivers/board','boards/erhai','tools/build-support/turnipmetal.py','pins/turnipmetal.lock.toml','tests/host-tests.toml','LICENSE','LICENSES','NOTICE'])
    with tarfile.open(fileobj=io.BytesIO(data)) as a:a.extractall(source,filter='data')
    p=source/'drivers/soc/display/Sm8750Dpu/DpuDsc.h';s=p.read_text()
    if s.count(OLD)!=1:raise ValueError('changed pinned DSC source')
    p.write_text(s.replace(OLD,NEW))
    recipe,=[x['run'] for x in tomllib.loads((source/'tests/host-tests.toml').read_text())['test'] if x['name']=='display']
    build=out/'build';build.mkdir()
    r=strictlog.execute(['bash','-eo','pipefail','-c',recipe],out/'display.log',
        cwd=source,env=dict(os.environ,TURNIPMETAL=str(turnip.resolve()),OUT=str(build),PYTHONDONTWRITEBYTECODE='1'),timeout=420)
    (out/'result.json').write_text(json.dumps(r,indent=2)+'\n')
    print(r,flush=True)
    if r['status']!='PASS':raise RuntimeError('patched reference test failed; no FC source flag changed')
if __name__=='__main__':
    import argparse
    p=argparse.ArgumentParser(description=__doc__);p.add_argument('--system',type=Path,required=True)
    p.add_argument('--turnipmetal',type=Path,required=True);p.add_argument('--out',type=Path,required=True)
    a=p.parse_args();exercise(a.system.resolve(),a.turnipmetal.resolve(),a.out.resolve())
