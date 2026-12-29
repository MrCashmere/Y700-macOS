#!/usr/bin/env python3
# SPDX-License-Identifier: LicenseRef-MITNC-1.0
"""Replay the same normal encoder workloads against the exact previous and new FC stages."""
import argparse
import hashlib
import importlib.util
import io
import json
import os
from pathlib import Path
import re
import subprocess
import sys
import tarfile
import tomllib

import portrait_encode
import strictlog
import video_candidate

HERE=Path(__file__).resolve().parent
ROOT=HERE.parents[1]
PRIOR='4ee6f9913e39e420458d27e82e0a1f9f7284b5ba'
SOURCE='y700_turnipmetal/v100'
PATTERN=re.compile(r'^FC portrait: geometry=(\d+) surface=(\d+) protocol=(\d+) actual_copies=(\d+) layouts=(\d+) '
                   r'geometry_miss=(\d+) surface_miss=(\d+) protocol_miss=(\d+) other_miss=(\d+)$',re.M)
KEYS=('geometry_cases','surface_cases','protocol_cases','active_plane_pairs_copied','accepted_layouts',
      'geometry_mismatches','surface_mismatches','protocol_mismatches','other_mismatches')
def sha(path):return hashlib.sha256(path.read_bytes()).hexdigest()

PIN=tomllib.loads((HERE / 'inputs.toml').read_text())['system']['commit']
def reference(system,out):
    # Compile the unmodified encoder geometry header from the actual fixed Git tree.
    # The board header generator reads only public configuration; no FW bytes or hardware.
    if subprocess.check_output(['git','-C',system,'rev-parse','HEAD'],text=True).strip()!=PIN:
        raise ValueError('wrong official upstream')
    root=out/'upstream';root.mkdir()
    paths=('drivers/soc/video/VideoEncGeometry.h','drivers/soc/video/VideoBuffers.h',
           'drivers/soc/video/VideoHw.h','drivers/soc/video/VideoGeometry.h','drivers/soc/video/vt/Sm8750VideoCaps.h',
           'drivers/soc/video/video-pin.py','boards/erhai/board.toml','pins/vendor-firmware.lock.toml')
    data=subprocess.check_output(['git','-C',system,'archive',PIN,'--',*paths])
    with tarfile.open(fileobj=io.BytesIO(data)) as ar:ar.extractall(root,filter='data')
    subprocess.run([sys.executable,'-B','drivers/soc/video/video-pin.py','boards/erhai/board.toml',
                    'pins/vendor-firmware.lock.toml','ErhaiVideoBoard.h'],cwd=root,check=True)
    unit=root/'dimensions.cpp'
    unit.write_text('''#include <cstdio>
#include "VideoEncGeometry.h"
int main() {
  using G=sm8750video::session::EncGeometry;
  struct Example { unsigned w,h; bool eight,ten; };
  for (Example c: {Example{3040,1904,true,true},{1904,3040,true,true},{2160,4096,true,true},
         {4096,2160,true,true},{4096,2176,true,true},{4096,2304,true,false},
         {7680,4320,true,false},{3040,1903,false,false}}) {
    bool a=G::supports(c.w,c.h,8), b=G::supports(c.w,c.h,10);
    if(a!=c.eight || b!=c.ten) return 1;
    std::printf("%u %u %u %u\\n",c.w,c.h,a,b);
  }
}''')
    cmd=[os.getenv('CXX','c++'),'-std=c++17','-O1','-include','initializer_list','-I.','-Idrivers/soc/video',unit.name,'-o','reference']
    subprocess.run(cmd,cwd=root,check=True)
    lines=subprocess.check_output(['./reference'],cwd=root,text=True).splitlines()
    result=dict(pin=PIN,geometry_header_sha256=sha(root/paths[0]),checks=2*len(lines),
                rows=[dict(zip(('width','height','eight','ten'),map(int,x.split()))) for x in lines])
    (out/'reference.json').write_text(json.dumps(result,indent=2)+'\n')
    return result

def run(out,system):
    out.mkdir(parents=True,exist_ok=False)
    paths=[f'{SOURCE}/{p}' for p in ('video_candidate.py','video-corrupt.inc','SpareSurfaceCredits.h')]
    raw=subprocess.check_output(['git','-C',ROOT,'archive',PRIOR,'--',*paths])
    with tarfile.open(fileobj=io.BytesIO(raw)) as ar:ar.extractall(out/'previous',filter='data')
    spec=importlib.util.spec_from_file_location('previous_video_candidate',out/'previous'/paths[0])
    module=importlib.util.module_from_spec(spec);spec.loader.exec_module(module)
    print("pinned upstream:",reference(system,out))
    runs={}
    for label,generator in (('prior',module),('current',video_candidate)):
        work=out/label;work.mkdir()
        v=generator.stage(ROOT,work/'source')
        if label=='prior':portrait_encode.tests(v)
        manifest=tomllib.loads((v.parents[2]/'tests/host-tests.toml').read_text())
        recipe,=[t['run'] for t in manifest['test'] if t['name']=='video-encode']
        # Only replay the real VT session executable. The normal --video-out
        # also runs the two other encoder binaries and the remaining video lanes.
        before='for t in enc_host vt_enc_host; do'
        after='done\nc++ -std=c++17'
        if recipe.count(before)!=1 or recipe.count(after)!=1:raise ValueError('changed encoder recipe')
        setup=recipe.split(before)[0]; session='c++ -std=c++17'+recipe.split(after)[1]
        log=work/'session.log'; build=work/'host';build.mkdir()
        result=strictlog.execute(['bash','-eo','pipefail','-c',setup+session],log,cwd=v.parents[2],
            env=dict(os.environ,OUT=str(build),PYTHONDONTWRITEBYTECODE='1'))
        matches=PATTERN.findall(log.read_text())
        if len(matches)!=1 or result['sanitizer_lines']: raise ValueError(f'{label}: missing clean completed replay; {log}')
        runs[label]=dict(zip(KEYS,map(int,matches[0])),exit=result['exit'],
                         sanitizer_lines=result['sanitizer_lines'],fixture_sha256=sha(v/'tests/vt_enc_host_session.cpp'),
                         session_sha256=sha(v/'vt/Sm8750VideoVTEncHost.cpp'),log_sha256=sha(log))
    a,b=runs['prior'],runs['current']
    if not(a['exit']==1 and b['exit']==0 and a['fixture_sha256']==b['fixture_sha256'] and
           a['session_sha256']!=b['session_sha256'] and
           [a[k] for k in KEYS[:3]]==[b[k] for k in KEYS[:3]]==[54,108,54] and
           [a[k] for k in KEYS[5:]]==[12,24,12,0] and [b[k] for k in KEYS[5:]]==[0,0,0,0] and
           a['active_plane_pairs_copied']==6 and b['active_plane_pairs_copied']==12):
        raise ValueError('wrong old/new control: '+str(runs))
    (out/'comparison.json').write_text(json.dumps(runs,indent=2)+'\n')
    print(json.dumps(runs,indent=2))

if __name__=='__main__':
    p=argparse.ArgumentParser(description=__doc__);p.add_argument('--out',type=Path,required=True);p.add_argument('--system',type=Path,required=True)
    a=p.parse_args();run(a.out.resolve(),a.system.resolve())
