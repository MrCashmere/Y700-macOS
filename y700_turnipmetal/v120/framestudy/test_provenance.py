# SPDX-License-Identifier: LicenseRef-MITNC-1.1
"""Seven independent-capture controls through lab.py and the pinned pre-fix comparator."""
import argparse, json, subprocess as sp, sys, tempfile
from pathlib import Path
HERE=Path(__file__).resolve().parent
ROOT=HERE.parents[2]
OLD='c56a38286887e5cbe880cfbe7353e81c69ef4682'
ERR='frame-profile: inconclusive: byte-identical device summaries cannot establish independent captures'
def main():
    p=argparse.ArgumentParser(description=__doc__);p.add_argument('--json',type=Path);args=p.parse_args()
    rows=[]
    with tempfile.TemporaryDirectory() as tmp:
        t=Path(tmp)
        (t/'prior.py').write_bytes(sp.check_output(['git','-C',ROOT,'show',OLD+':'+str((HERE/'compare.py').relative_to(ROOT))]))
        sample={'shown_frames':3,'frame_ms':{'n':2,'p95':10.0},'flipped_frames':2,'copied_frames':1,
                'duration_s':0.02,'display_wrapped':0,'gpu_wrapped':0,'long_frame_threshold_ms':16.667,
                'active_vsync_ms':{'mean':8.0,'n':1},'late_gpu_retire_observations':0,'vsync_discontinuities':0}
        for label,kind,variant,expected in [
            ('device-same-file','device','shared',2),('device-byte-copy','device','copy',2),
            ('synthetic-shared-positive-control','synthetic','shared',0),
            ('synthetic-copy-positive-control','synthetic','copy',0),
            ('distinct-device-aggregates','device','different',0),('distinct-synthetic-aggregates','synthetic','different',0),
            ('distinct-bytes-do-not-prove-different-throughput','device','other-observation',0)]:
            raw=json.dumps(sample).encode();(t/'left.out').write_bytes(raw)
            alt=dict(sample)
            if variant=='different':alt['frame_ms']={'n':2,'p95':12.0}
            if variant=='other-observation':alt['late_gpu_retire_observations']=1
            (t/'right.out').write_bytes(raw if variant in ('shared','copy') else json.dumps(alt).encode())
            for side in ('left','right'):
                spec={'effect':'solid' if side=='left' else 'blur','capture_id':side,'board':'TB322FC','system_commit':'S',
                      'graphics_commit':'G','display':'internal','mode_hz':120,'scale_percent':100,'window_px':[640,480],
                      'interaction':'drag','duration_goal_s':0.025,'evidence':kind,
                      'summary':'left.out' if variant=='shared' else side+'.out'}
                (t/(side+'.json')).write_text(json.dumps(spec))
            def call(exe,action):
                return sp.run([sys.executable,'-B',exe,*action,t/'left.json',t/'right.json'],capture_output=True,text=True)
            prev=call(t/'prior.py',[]);now=call(ROOT/'y700_turnipmetal/lab.py',['frame-profile'])
            assert prev.returncode==0 and json.loads(prev.stdout)['right_minus_left_shown_event_hz']==0.0
            if expected:
                assert now.returncode==expected and now.stderr.strip()==ERR,(label,now)
                result='INCONCLUSIVE'
            else:
                s=json.loads(now.stdout)
                assert now.returncode==0 and s['right_minus_left_shown_event_hz']==0.0 and 'excludes leading/trailing stalls' in s['scope']
                assert s['right_minus_left_frame_p95_ms']==(2.0 if variant=='different' else 0.0)
                result='COMPARED'
            rows.append({'name':label,'evidence':kind,'fixture':variant,'expected_exit':expected,'actual_exit':now.returncode,
                         'result':result,'prior_exit':prev.returncode})
    out={'prior':OLD,'source':sp.check_output(['git','-C',ROOT,'rev-parse','HEAD'],text=True).strip(),'scope':'synthetic inputs including device-labelled negative controls, no device','passed':len(rows),'rows':rows}
    if args.json:
        with args.json.open('x') as f:json.dump(out,f,indent=2);f.write('\n')
    print(f'{len(rows)}/7 provenance controls PASS; prior accepted both identical device-labelled inputs')
if __name__=='__main__':main()
