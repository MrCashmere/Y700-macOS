#!/usr/bin/env python3
# SPDX-License-Identifier: LicenseRef-MITNC-1.0
"""Reproduce the prior/current FC colour comparison (normal display lane tests current)."""
import argparse
import hashlib
import json
import os
from pathlib import Path
import re
import subprocess
import sys

from display_candidate import check_git, LEGACY, ELDEN
from panel_color import prepare_color, PIN, HERE
sys.path.insert(0, str(HERE.parents[1]))
from y700_powerkit import cold
import strictlog
import test_color

PATTERN = re.compile(r'^FC-PCC: (\d+) checks, (\d+) mismatches, (\d+) two-half worker cases, half-blue Q15=(0x[0-9a-f]+)$',re.M)
def run(legacy,elden,system,out):
    for repo,pin in ((legacy,LEGACY),(elden,ELDEN),(system,PIN)): check_git(repo,pin)
    os.environ['Y700_TM03']='1'
    os.environ['Y700_ELDEN_SOURCE']=str(elden)
    if os.environ.get('Y700_TM03_PANEL_144'): raise ValueError('use default FC 4-rate profile')
    out.mkdir(parents=True,exist_ok=False)
    results={}
    for name in ('prior','current'):
        staged=out/(name+'-source')
        if name=='prior': cold.prepare(staged,upstream_root=legacy)
        else: prepare_color(staged,legacy,system)
        log=out/(name+'.log')
        rc=strictlog.execute([sys.executable,'-B',__file__,'--worker',staged,out/(name+'-work')],log)
        matches=PATTERN.findall(log.read_text())
        if len(matches)!=1 or rc['sanitizer_lines']: raise ValueError('missing clean colour decision from '+name)
        n,miss,w,blue=matches[0]
        def sha(p):return hashlib.sha256(p.read_bytes()).hexdigest()
        results[name]=dict(checks=int(n),mismatches=int(miss),worker_cases=int(w),half_blue_q15=blue,
                           exit=rc['exit'],sanitizer_lines=rc['sanitizer_lines'],worker_sha256=sha(staged/'DpuSlices.cpp'),
                           whitepoint_sha256=sha(staged/'DpuNightShift.h'))
    (out/'comparison.json').write_text(json.dumps(results,indent=2)+'\n')
    a,b=(results[k] for k in ('prior','current'))
    # Check the actual old failure and new result. Compiler/tool errors, sanitizer
    # diagnostics, missing/skipped checks and an unchanged header are not red/green.
    if not (a['checks']==b['checks'] and a['worker_cases']==b['worker_cases'] and
            a['mismatches']>0 and a['exit']==1 and a['half_blue_q15']=='0x4000' and
            b['mismatches']==b['exit']==0 and b['half_blue_q15']=='0x5d68' and
            a['worker_sha256']==b['worker_sha256'] and a['whitepoint_sha256']!=b['whitepoint_sha256']):
        raise ValueError('wrong colour control results')
    print(json.dumps(results,indent=2))

if __name__=='__main__':
    if len(sys.argv)==4 and sys.argv[1]=='--worker':
        try:test_color.test(Path(sys.argv[3]),prepared=Path(sys.argv[2]),test_source=HERE/'panel-color.cpp')
        except subprocess.CalledProcessError as ex:sys.exit(ex.returncode)
    else:
        p=argparse.ArgumentParser(description=__doc__)
        for k in ('legacy','elden','system','out'):p.add_argument('--'+k,type=Path,required=True)
        a=p.parse_args();run(*(x.resolve() for x in (a.legacy,a.elden,a.system,a.out)))
