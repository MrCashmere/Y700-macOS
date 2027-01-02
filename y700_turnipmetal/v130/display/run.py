# SPDX-License-Identifier: LicenseRef-MITNC-1.1
"""R2011-R2510: actual Linux erhai-bench and lab.py frame-profile with versioned raw fixtures."""
import argparse
import hashlib
import itertools
import json
import os
from pathlib import Path
import subprocess as sp
import sys

HERE = Path(__file__).resolve().parent
ROOT = HERE.parents[2]
# Reuse the historical fixture layout, but pass our explicit schema below.
sys.path.insert(0, str(ROOT/'y700_turnipmetal/v120/framestudy'))
from audit500 import E, HEADER, ev
S130='58fbb28c3de8e10b79753f79461ecf30169f9f17'
BASE='5910837720e40f71ca633b46d8f33f77fa05954b'
BENCH=ROOT/'y700-macos/userland/bench'
BASE_COMPARE=ROOT/'y700_turnipmetal/v120/framestudy/compare.py'
PRODUCER='drivers/soc/frametrace/FrameTrace.h'
RINGS='drivers/soc/gpu/Sm8750Gpu/adreno830/A830Rings.cpp'
NATIVE='drivers/soc/display/NativeGopDisplay/NativeGopDisplay.cpp'
SHA=lambda b: hashlib.sha256(b).hexdigest()

def ring(events, version, timebase=(1,1), cap=None):
    events=sorted(events,key=lambda e:e[0])
    cap=max(len(events),1) if cap is None else cap
    slots=[bytes(E.size)]*cap
    for i,e in enumerate(events): slots[i%cap]=E.pack(*e)
    return HEADER.pack(0x31525445,version,E.size,cap,0,*timebase,0,len(events),0)+b''.join(slots)

def git(*args):
    return sp.check_output(['git',*map(str,args)]).decode().strip()

def main():
    a=argparse.ArgumentParser(description=__doc__)
    a.add_argument('--system',required=True,type=Path);a.add_argument('--out',required=True,type=Path)
    opt=a.parse_args(); out=opt.out.resolve(); system=opt.system.resolve()
    if out.exists() or out.is_relative_to(ROOT): a.error('new external output directory required')
    if git('-C',system,'rev-parse','HEAD') != S130: a.error('incorrect S130 checkout')
    # Verify exact producer contract; this is provenance, not an extra counted test.
    expected={'#define ERHAI_TRACE_VERSION 2u':PRODUCER,
              'RING_TRACE(kErhaiTraceGpuRetire,fence,traced_[r],r)':RINGS,
              'RING_TRACE(kErhaiTraceGpuSubmit,*seq,context,on)':RINGS,
              'kErhaiTraceSwapProgram, swapID, 0':NATIVE,
              '(latched ? 1u : 0u) | what':NATIVE}
    for token,path in expected.items():
        actual_file=(system/path).read_bytes()
        assert actual_file==sp.check_output(['git','-C',system,'show',S130+':'+path]),path
        assert token in actual_file.decode(),token
    upstream_analyzer=system/'userland/bench/FrameTraceAnalyze.h'
    assert upstream_analyzer.read_bytes()==sp.check_output(['git','-C',system,'show',S130+':userland/bench/FrameTraceAnalyze.h'])
    out.mkdir()
    cc=os.environ.get('CC','cc')
    compiler=sp.check_output([cc,'--version'],text=True)
    compiler_flags=['-std=c11','-O1','-g','-Wall','-Wextra','-Werror','-pthread','-fno-omit-frame-pointer',
           '-no-pie','-fsanitize=address,undefined','-fno-sanitize-recover=all']
    if 'gcc' in sp.check_output([cc,'-v'],stderr=sp.STDOUT,text=True).lower(): compiler_flags+=['-Wno-format-truncation']
    env=dict(os.environ,ASAN_OPTIONS=os.environ.get('ASAN_OPTIONS','detect_leaks=0:halt_on_error=1'),
             UBSAN_OPTIONS=os.environ.get('UBSAN_OPTIONS','halt_on_error=1'))
    exe=out/'erhai-bench'
    source=git('-C',ROOT,'rev-parse','HEAD')
    tree=git('-C',ROOT,'rev-parse','HEAD^{tree}')
    watched=(BENCH/'FrameTraceAnalyze.h',BENCH/'erhai-bench.c',BASE_COMPARE,
             Path(__file__).resolve(),HERE/'prior_s130.c',ROOT/'y700_turnipmetal/lab.py',
             ROOT/'y700_turnipmetal/v120/framestudy/audit500.py',
             ROOT/'y700-macos/drivers/soc/frametrace/FrameTrace.h')
    source_files={str(path.relative_to(ROOT)):SHA(path.read_bytes()) for path in watched}
    sp.run([cc,*compiler_flags,BENCH/'erhai-bench.c','-o',exe],check=True)
    prior_exe=out/'prior-s130'
    sp.run([cc,*compiler_flags,'-I',system/'userland/bench',HERE/'prior_s130.c','-o',prior_exe],check=True)
    prior_ring=sp.check_output([prior_exe],env=env,text=True).strip()
    assert prior_ring=='gpu samples=1 mean_ms=2.0',prior_ring
    old_compare=out/'base-compare.py'
    old_compare.write_bytes(sp.check_output(['git','-C',ROOT,'show',BASE+':'+str(BASE_COMPARE.relative_to(ROOT))]))
    rows=[]
    def run(argv):
        p=sp.run(list(map(str,argv)),capture_output=True,text=True,env=env)
        if p.returncode not in (0,1,2) or 'Sanitizer' in p.stderr or 'runtime error:' in p.stderr:
            raise RuntimeError(repr((argv,p.returncode,p.stderr)))
        return p.returncode,json.loads(p.stdout) if p.returncode==0 else p.stderr.strip()
    def fixture(g,d,vg=2,vd=2,gt=(1,1),dt=(1,1),gpu_cap=None):
        gb=ring(g,vg,gt,gpu_cap) if g is not None else None; db=ring(d,vd,dt)
        if gb is not None:(out/'gpu.bin').write_bytes(gb)
        (out/'display.bin').write_bytes(db)
        rc,s=run([exe,'trace','analyze',out/'gpu.bin' if gb is not None else '-',out/'display.bin',str(hz)])
        return rc,s,{'gpu_sha256':SHA(gb) if gb is not None else None,'display_sha256':SHA(db)}
    def row(name,params,expected,actual,**extra):
        r=dict(round=2011+len(rows),name=name,input=params,expected=expected,actual=actual,
               status='PASS' if expected==actual else 'FAIL',**extra)
        rows.append(r)
        with (out/'rounds.jsonl').open('a',encoding='utf-8') as f:
            f.write(json.dumps(r,sort_keys=True,allow_nan=False)+'\n')
    def display(f,flip):
        return [ev(0,16,17),ev(2,17,17,0,91),ev(5,18,91,f,7),ev(10,21,91,2+flip)]
    def metrics(s):
        assert isinstance(s,dict),s
        return [s['gpu_render_ms']['n'],s['gpu_render_ms']['mean'],
                s['gpu_prior_overlap_ms']['n'],s['gpu_prior_overlap_ms']['mean'],
                s['gpu_final_tail_ms']['mean'],s['late_gpu_retire_observations'],
                s['gpu_ambiguous_fences'],s['shown_frames'],s['flipped_frames'],
                s['trace_schema'],'gpu_retire_polled' in s]
    hz=120
    # Separate non-numbered controls for the v2 producer's coverage flags.
    # The source sets "finished" on non-timeout errors too, so bit 0 by
    # itself plus a numeric fence must not imply that GPU work completed.
    extra_controls=[]
    for fd in (0,3,4,5,6,7):
        g=[ev(1,1,42,1,0),ev(4,2,42,41,0)]
        d=[ev(2,17,1,0,91),ev(5,18,91,42,fd),ev(10,21,91,3)]
        rc,s,_=fixture(g,d)
        observed=s["gpu_render_ms"]["n"]
        want=int(fd==7)
        assert rc==0 and observed==want,(fd,s)
        extra_controls.append(dict(fence_flags=fd,expected=want,actual=observed,status='PASS'))
    # A: 5 producer schedules × 5 fence interval forms × 2 rings × 2 display outcomes.
    for schedule,interval,route,flip in itertools.product(
         ('interleaved','wrong-only','late','other-after-bound','same-after-bound'),
         ('isolated','rollover','batch','excluded-prev','not-reached'),(0,1),(0,1)):
        f,prev,done={'isolated':(40,39,40),'rollover':(1,0xffffffff,1),'batch':(40,37,42),
                    'excluded-prev':(40,40,41),'not-reached':(40,37,39)}[interval]
        before_prev=(prev-1)&0xffffffff
        peer=1-route
        g=[ev(1,1,f,11,route),ev(3,2,prev,before_prev,route),ev(4,2,done,prev,peer)]
        # The predecessor itself must not cover the tested fence (excluded-prev case).
        # For prev==f it is an actual earlier completion; use a non-covering predecessor instead.
        if interval=='excluded-prev':g[1]=ev(3,2,prev-1,prev-2,route)
        t=12 if schedule=='late' else 6
        if schedule!='wrong-only':g.append(ev(t,2,done,prev,route))
        if schedule in ('other-after-bound','same-after-bound'):
            g.append(ev(5.5,1,f,12,peer if schedule=='other-after-bound' else route))
        valid=interval in ('isolated','rollover','batch') and schedule not in ('wrong-only','same-after-bound','late')
        split=valid and interval!='batch'
        late=interval in ('isolated','rollover','batch') and schedule=='late'
        rc,s,p=fixture(g,display(f,flip)); p.update(schedule=schedule,interval=interval,ring=route,flip=flip)
        expect=[int(valid),5.0 if valid else 0.0,int(split),2.0 if split else 0.0,
                3.0 if split else 0.0,int(late),0,1,flip,2,False]
        row(f'A/{schedule}/{interval}/ring{route}/flip{flip}',p,expect,metrics(s))
    # B: ring collisions, later reuse and overwritten history. Independently verify rate-based threshold.
    for life,hz,wrapped,route in itertools.product(
        ('same-before','different-before','different-after','same-after','same-tick-other'),
        (60,90,120,144,165),(False,True),(0,1)):
        f=70;peer=1-route
        g=[ev(0,3,800,500,0),ev(1,1,f,10,route),ev(3,2,f-1,f-2,route),ev(4,2,f,f-1,peer),ev(6,2,f,f-1,route)]
        extra_t={'same-before':2,'different-before':2,'different-after':5.5,'same-after':5.5,'same-tick-other':1}[life]
        extra_ring=route if life.startswith('same-') and life!='same-tick-other' else peer
        g.append(ev(extra_t,1,f,11,extra_ring))
        rc,s,p=fixture(g,display(f,1),gpu_cap=len(g)-1 if wrapped else None);p.update(life=life,hz=hz,wrapped=wrapped,ring=route)
        valid=not wrapped and life in ('same-before','different-after')
        sub=2 if life=='same-before' else 1
        ambiguity=not wrapped and life in ('different-before','same-tick-other')
        expect=[int(valid),6-sub if valid else 0,int(valid),3-sub if valid else 0,
                3 if valid else 0,0,int(ambiguity),1,1,2,False]+[int(wrapped),round(2000/hz,3)]
        row(f'B/{life}/{hz}hz/wrapped{int(wrapped)}/ring{route}',p,expect,metrics(s)+[s['gpu_wrapped'],s['long_frame_threshold_ms']])
    # C: v2 pointer updates and new frames, tick zero, different clocks, actual vsync independent.
    for pattern,hz,tb,origin in itertools.product(
        ((4,4,4),(6,4,3),(3,2,6),(0,1,4),(7,7,7)),(60,90,120,144,165),
        ((1,1),(125,3)),(0,10**15)):
        tick=10_000_000*tb[1]//tb[0]
        d=[(origin+i*tick,21,100+i,b,0) for i,b in enumerate(pattern)]
        d += [(origin+i*tick,24,i+1,0,2) for i in range(3)]
        rc,s,p=fixture([],d,gt=tb,dt=tb);p.update(flags=pattern,hz=hz,timebase=tb,origin=origin)
        frame=[i for i,b in enumerate(pattern) if b&2]; ptr=[i for i,b in enumerate(pattern) if b&4]
        def mean(indices):return (indices[-1]-indices[0])*10/(len(indices)-1) if len(indices)>1 else 0
        intervals=[10*(b-a) for a,b in zip(frame,frame[1:])]
        expect=[len(frame),sum(bool(pattern[i]&1) for i in frame),len(ptr),max(len(frame)-1,0),mean(frame),
                max(len(ptr)-1,0),mean(ptr),sum(x>2000/hz for x in intervals),
                (frame[-1]-frame[0])/100 if len(frame)>1 else 0,2,10.0]
        actual=[s['shown_frames'],s['flipped_frames'],s['pointer_updates'],s['frame_ms']['n'],s['frame_ms']['mean'],
                s['pointer_ms']['n'],s['pointer_ms']['mean'],s['long_frames'],s['duration_s'],s['active_vsync_ms']['n'],s['active_vsync_ms']['mean']]
        row(f'C/flags{"-".join(map(str,pattern))}/{hz}hz/{tb[0]}-{tb[1]}/origin{origin}',p,expect,actual)
    # D: actual decoder error paths and accepted compatible pairs.
    hz=120
    for pair,clocks,kind in itertools.product(((1,1),(2,2),(1,2),(2,1),(3,2)),
        (((1,1),(1,1)),((2,2),(3,3)),((1,2),(1,1)),((1,0),(1,1)),((1,1),(0,1))),
        ('both','gpu-absent','gpu-empty','display-empty')):
        vg,vd=pair;gt,dt=clocks
        g=None if kind=='gpu-absent' else ([] if kind=='gpu-empty' else [ev(1,1,20,1,0)])
        d=[] if kind=='display-empty' else [ev(2,21,10,1 if vd==1 else 3)]
        rc,s,p=fixture(g,d,vg,vd,gt,dt);p.update(versions=pair,clocks=clocks,kind=kind)
        if g is not None and vg not in (1,2):want=[1,'trace: invalid GPU trace buffer']
        elif g is not None and vg!=vd:want=[1,'trace: incompatible trace schemas']
        elif not all(dt) or (g is not None and (not all(gt) or gt[0]*dt[1]!=dt[0]*gt[1])):
            want=[1,'trace: missing or incompatible capture timebase']
        else:want=[0,vd,len(d)]
        actual=[rc,s] if rc else [rc,s['trace_schema'],s['shown_frames']]
        row(f'D/schema{vg}-{vd}/clock{gt}-{dt}/{kind}',p,want,actual)
    # E: actual analyzer JSON plus paired lab.py comparator. Device-labelled fixtures remain synthetic.
    for variant,evidence,version,hz in itertools.product(
        ('byte-identical','json-equivalent','distinct','schema-mismatch','duration-mismatch'),
        ('device','synthetic'),(1,2),(60,90,120,144,165)):
        shown_flags=1 if version==1 else 3
        _,left,p=fixture([], [ev(0,21,10,shown_flags),ev(10,21,11,shown_flags),ev(20,21,12,shown_flags)],version,version)
        right=dict(left)
        if variant=='distinct':
            _,right,_=fixture([], [ev(0,21,10,shown_flags),ev(11,21,11,shown_flags),ev(22,21,12,shown_flags)],version,version)
        elif variant=='schema-mismatch':
            ov=3-version; f=1 if ov==1 else 3
            _,right,_=fixture([], [ev(0,21,10,f),ev(10,21,11,f),ev(20,21,12,f)],ov,ov)
        elif variant=='duration-mismatch':
            _,right,_=fixture([], [ev(0,21,10,shown_flags),ev(20,21,11,shown_flags),ev(40,21,12,shown_flags)],version,version)
        lb=json.dumps(left).encode(); rb=json.dumps(right,sort_keys=True,indent=2).encode() if variant=='json-equivalent' else json.dumps(right).encode()
        (out/'left.out').write_bytes(lb); (out/'right.out').write_bytes(rb)
        for side,eff in (('left','solid'),('right','blur')):
            spec=dict(capture_id=side,board='TB322FC',system_commit=S130,graphics_commit='G130',
                      display='internal',mode_hz=hz,scale_percent=100,window_px=[640,480],
                      interaction='same synthetic drag',duration_goal_s=0.1,evidence=evidence,
                      effect=eff,summary=side+'.out')
            (out/(side+'.json')).write_text(json.dumps(spec))
        args=[out/'left.json',out/'right.json']
        rc,s=run([sys.executable,'-B',ROOT/'y700_turnipmetal/lab.py','frame-profile',*args])
        if evidence=='device' and variant in ('byte-identical','json-equivalent'):
            want=[2,'byte-identical' if variant=='byte-identical' else 'equivalent']
        elif variant=='schema-mismatch':want=[2,'unmatched trace schemas']
        elif variant=='duration-mismatch':want=[2,'more than 25 percent']
        else:want=[0,1.0 if variant=='distinct' else 0.0,version]
        if rc:
            marker=next((x for x in ('byte-identical','equivalent','unmatched trace schemas','more than 25 percent') if x in s),s)
            actual=[rc,marker]
        else:actual=[rc,s['right_minus_left_frame_p95_ms'],s['trace_schema']]
        p=dict(variant=variant,evidence=evidence,schema=version,hz=hz,left_sha256=SHA(lb),right_sha256=SHA(rb))
        extra={}
        if variant=='json-equivalent' and evidence=='device':
            pr,ps=run([sys.executable,'-B',old_compare,*args]);extra['prior_observed']=[pr,ps.get('right_minus_left_shown_event_hz') if not pr else ps]
            assert extra['prior_observed']==[0,0.0]
        row(f'E/{variant}/{evidence}/v{version}/{hz}hz',p,want,actual,**extra)
    assert len(rows)==500 and len({r['name'] for r in rows})==500
    failures=[r for r in rows if r['status']!='PASS']
    assert source==git('-C',ROOT,'rev-parse','HEAD')
    assert source_files=={str(path.relative_to(ROOT)):SHA(path.read_bytes()) for path in watched}
    receipt=dict(system=S130,source=source,source_tree=tree,compiler=compiler,flags=compiler_flags,
        env={k:env[k] for k in ('ASAN_OPTIONS','UBSAN_OPTIONS')},
        upstream={p:SHA((system/p).read_bytes()) for p in set(expected.values())|{'userland/bench/FrameTraceAnalyze.h'}},
        source_files=source_files,prior_s130_ambiguous_attribution=prior_ring,
        rounds_sha256=SHA((out/'rounds.jsonl').read_bytes()),rounds=len(rows),passed=len(rows)-len(failures),
        extra_controls=extra_controls,scope='synthetic Linux ASan/UBSan CLI; no physical device or Mac GPU')
    (out/'receipt.json').write_text(json.dumps(receipt,indent=2)+'\n')
    print(f'{receipt["passed"]}/500 PASS; {len(failures)} failed')
    if failures:
        print(json.dumps(failures[:6],indent=2));sys.exit(1)
if __name__=='__main__':main()
