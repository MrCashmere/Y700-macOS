# SPDX-License-Identifier: LicenseRef-MITNC-1.1
"""Malformed summary regression via the public lab.py frame-profile CLI (not part of R2011–2510)."""
import argparse
import json
from pathlib import Path
import subprocess
import sys
import tempfile
ROOT=Path(__file__).resolve().parents[3]

def main():
    ap=argparse.ArgumentParser(description=__doc__)
    ap.add_argument('--out',type=Path)
    args=ap.parse_args()
    cases=[
      ('array',[], 'summary must be a JSON object'),
      ('null',None, 'summary must be a JSON object'),
      ('string','not an object', 'summary must be a JSON object'),
      ('bool',True,'summary must be a JSON object'),
      ('number',12,'summary must be a JSON object'),
      ('schema-bool',{'trace_schema':True},'unknown trace schema'),
      ('schema-string',{'trace_schema':'2'},'unknown trace schema'),
      ('schema-null',{'trace_schema':None},'unknown trace schema'),
      ('schema-zero',{'trace_schema':0},'unknown trace schema'),
      ('schema-three',{'trace_schema':3},'unknown trace schema')]
    rows=[]
    with tempfile.TemporaryDirectory() as d:
        t=Path(d)
        for side,eff in (('left','solid'),('right','blur')):
            spec=dict(capture_id=side,board='TB322FC',system_commit='S',graphics_commit='G',display='internal',
                      mode_hz=120,scale_percent=100,window_px=[640,480],interaction='drag',duration_goal_s=1,
                      evidence='synthetic',effect=eff,summary='malformed.out')
            (t/(side+'.json')).write_text(json.dumps(spec))
        for name,value,reason in cases:
            (t/'malformed.out').write_text(json.dumps(value))
            p=subprocess.run([sys.executable,'-B',ROOT/'y700_turnipmetal/lab.py','frame-profile',t/'left.json',t/'right.json'],
                             capture_output=True,text=True)
            expected=[2,'frame-profile: '+reason]
            actual=[p.returncode,p.stderr.strip()]
            assert actual==expected and not p.stdout,(name,actual,expected)
            rows.append(dict(name=name,input=value,expected=expected,actual=actual,status='PASS'))
    if args.out:
        with args.out.open('x',encoding='utf-8') as f:
            for row in rows:f.write(json.dumps(row,sort_keys=True)+'\n')
    print(f'{len(rows)}/{len(cases)} malformed summary/schema controls PASS')
if __name__=='__main__': main()
