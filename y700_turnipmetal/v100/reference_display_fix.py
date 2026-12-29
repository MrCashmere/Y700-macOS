# SPDX-License-Identifier: LicenseRef-MITNC-1.0
"""Run the pinned upstream display tests including the upstream DSC fix.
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
# 45ab691 fixes this in the 1.0.1 system. Do not apply the old workaround
# or substitute a locally modified header for the pinned test.
DSC='  constexpr uint32_t kMuxWord = 48, kSsmDelay = 4 * (Sm8750DpuDscConfig::kBpc + 3) + kMuxWord - 1, kOutputBits = 64;'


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
    if s.count(DSC)!=1:raise ValueError('changed pinned DSC source')
    recipe,=[x['run'] for x in tomllib.loads((source/'tests/host-tests.toml').read_text())['test'] if x['name']=='display']
    build=out/'build';build.mkdir()
    env=dict(os.environ, TURNIPMETAL=str(turnip.resolve()), OUT=str(build), PYTHONDONTWRITEBYTECODE='1')
    env.pop('TURNIPMETAL_DIR', None)
    r=strictlog.execute(['bash','-eo','pipefail','-c',recipe],out/'display.log',
        cwd=source,env=env,timeout=420)
    (out/'result.json').write_text(json.dumps(r,indent=2)+'\n')
    print(r,flush=True)
    if r['status']!='PASS':raise RuntimeError('pinned reference test failed; no FC source flag changed')
if __name__=='__main__':
    import argparse
    p=argparse.ArgumentParser(description=__doc__);p.add_argument('--system',type=Path,required=True)
    p.add_argument('--turnipmetal',type=Path,required=True);p.add_argument('--out',type=Path,required=True)
    a=p.parse_args();exercise(a.system.resolve(),a.turnipmetal.resolve(),a.out.resolve())
