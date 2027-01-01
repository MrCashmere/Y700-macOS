# SPDX-License-Identifier: LicenseRef-MITNC-1.1
"""500 reproducible offline CLI scenarios. No live capture, attached devices or generated scores."""
import argparse, hashlib, itertools, json, math, os, struct, subprocess as sp, sys
from pathlib import Path

HERE = Path(__file__).resolve().parent
ROOT = HERE.parents[2]
BENCH = Path('y700-macos/userland/bench')
BASE = 'cf005115a2d38e364fbd815438f20564612f3bd7'
SHA = lambda b: hashlib.sha256(b).hexdigest()
E = struct.Struct('<Q4I')
HEADER = struct.Struct('<8I2Q')
assert E.size == 24 and HEADER.size == 48

def ring(events, timebase=(1, 1), cap=None):
    cap = max(len(events), 1) if cap is None else cap
    slots = [bytes(E.size)] * cap
    for i, (t, k, a, b, c) in enumerate(events):
        slots[i % cap] = E.pack(t, k, a, b, c)
    return HEADER.pack(0x31525445, 1, E.size, cap, 0, *timebase, 0, len(events), 0) + b''.join(slots)

def ev(ms, kind, a=0, b=0, c=0):
    return (round(ms * 1000000), kind, a, b, c)

def execute(argv):
    return sp.run(list(map(str, argv)), stdout=sp.PIPE, stderr=sp.PIPE, text=True)

def main():
    ap = argparse.ArgumentParser(description=__doc__)
    ap.add_argument('--out', type=Path, required=True)
    ap.add_argument('--sanitize', choices=('none', 'address,undefined'), default='address,undefined')
    args = ap.parse_args()
    out = args.out.resolve()
    if out.exists() or out.is_relative_to(ROOT):
        ap.error('new output directory outside checkout required')
    out.mkdir(parents=True)
    for p in (BENCH/'FrameTraceAnalyze.h', BENCH/'erhai-bench.c',
              Path('y700-macos/drivers/soc/frametrace/FrameTrace.h')):
        f = out/'prior'/p; f.parent.mkdir(exist_ok=True, parents=True)
        f.write_bytes(sp.check_output(['git', '-C', ROOT, 'show', f'{BASE}:{p}']))
    cc = os.environ.get('CC','cc')
    flags = ['-std=c11','-O1','-g','-Wall','-Wextra','-Werror','-pthread']
    if 'gcc' in sp.check_output([cc,'-v'], stderr=sp.STDOUT,text=True).lower():
        flags += ['-Wno-format-truncation']
    if args.sanitize != 'none':
        flags += ['-fno-omit-frame-pointer','-no-pie','-fsanitize='+args.sanitize,'-fno-sanitize-recover=all']
    for name, root in [('prior',out/'prior'), ('current',ROOT)]:
        sp.run([cc,*flags,root/BENCH/'erhai-bench.c','-o',out/(name+'-bench')],check=True)
    rows = []
    def fixtures(params,g,d,gt=(1,1),dt=(1,1),dcap=None):
        (out/'gpu.bin').write_bytes(ring(g,gt))
        (out/'disp.bin').write_bytes(ring(d,dt,dcap))
        params.update(gpu_sha256=SHA((out/'gpu.bin').read_bytes()), display_sha256=SHA((out/'disp.bin').read_bytes()))
    def analyze(hz=120,old=False):
        cmd=[out/('prior-bench' if old else 'current-bench'),'trace','analyze',out/'gpu.bin',out/'disp.bin',str(hz)]
        proc=execute(cmd)
        if proc.returncode not in (0,1,2) or any(x in proc.stderr for x in ('Sanitizer','runtime error:')):
            raise RuntimeError(f'{cmd}: {proc.returncode}: {proc.stderr}')
        return json.loads(proc.stdout) if not proc.returncode else {'error':proc.stderr.strip(),'exit':proc.returncode}
    def row(name, params, want, got, old=None):
        id=1011+len(rows)
        rec={'round':id,'name':name,'input':params,'expected':want,'actual':got,'pass':got==want}
        if old is not None:rec['prior_observed']=old
        rows.append(rec)
        with (out/'rounds.jsonl').open('a',encoding='utf-8') as fp:
            fp.write(json.dumps(rec,sort_keys=True,allow_nan=False)+'\n')
    # A: 100. Cross lifecycle, retire range/wrap and copy/flip, poll/IRQ.
    for life,band,irq,flip in itertools.product(('normal','late','reused-after-done','reused-before-program','covered-fence'),
            ('single','batch','rollover','excluded-prev','not-reached'),(0,1),(0,1)):
        f,prev,done={'single':(15,14,15),'batch':(35,33,37),'rollover':(1,0xffffffff,2),
                     'excluded-prev':(45,45,46),'not-reached':(55,53,54)}[band]
        p={'life':life,'range':band,'retire_source':'poll' if irq else 'irq','shown_by':'flip' if flip else 'copy'}
        sub=3 if life=='reused-before-program' else 2
        retire={'late':13,'reused-after-done':6}.get(life,8)
        g=[ev(sub,1,f),ev(retire,2,done,prev,irq)]
        if life=='reused-before-program':g += [ev(0,1,f),ev(1,2,done,prev,irq)]
        if life=='reused-after-done':g += [ev(8,1,f),ev(9,2,done,prev,irq)]
        d=[ev(1,16,10),ev(4,17,10,f+2 if life=='covered-fence' else f,9),ev(7,18,9,f,5),ev(10,21,9,flip)]
        fixtures(p,sorted(g),d)
        old,cur=analyze(old=True),analyze()
        matched=band not in ('excluded-prev','not-reached')
        n=int(matched and life!='late')
        def metrics(s):
            return [s['gpu_render_ms']['n'],s['gpu_render_ms']['mean']]
        want=[n,float(retire-sub) if n else 0.0,int(matched and life=='late')]
        row(f'A/{life}/{band}/poll{irq}/flip{flip}',p,want,metrics(cur)+[cur['late_gpu_retire_observations']],metrics(old))
    # B: 100. Hardware vsync is independent of shown-event cadence; include rollover and inactive gaps.
    for hz,seq,shown in itertools.product((60,90,120,144,165),('seq','wrap','repeat','skip','inactive'),('none','one','same-tick','flip-copy')):
        p={'hz':hz,'sequence':seq,'shown':shown}
        ns=round(1e9/hz)
        seqs={'seq':[5,6,7],'wrap':[0xffffffff,0,1],'repeat':[8,8,9],'skip':[5,7,8],'inactive':[4,5,6]}[seq]
        vs=[(i*ns,24,x,0,0 if seq=='inactive' and i==1 else 2) for i,x in enumerate(seqs)]
        ds={'none':[],'one':[ev(2,21,8,1)],'same-tick':[ev(4,21,9,0),ev(4,21,10,1)],
            'flip-copy':[ev(1,21,9,1),ev(9,21,10,0),ev(18,21,11,0)]}[shown]
        fixtures(p,[],sorted(vs+ds))
        s=analyze(hz);n={'repeat':1,'skip':1,'inactive':0}.get(seq,2)
        want=[3,2 if seq=='inactive' else 3,int(seq in ('skip','repeat')),n,round(ns/1e6,3) if n else 0.0,
              len(ds),sum(v[3] for v in ds),len(ds)-sum(v[3] for v in ds)]
        actual=[s['vsync_events'],s['active_vsync_events'],s['vsync_discontinuities'],s['active_vsync_ms']['n'],
                s['active_vsync_ms']['mean'],s['shown_frames'],s['flipped_frames'],s['copied_frames']]
        row(f'B/{hz}/{seq}/{shown}',p,want,actual)
    # C: 100. Mixed clocks are rejected regardless of observed activity; legal unreduced ratios allowed.
    for clock,shape,hz in itertools.product(('native','equivalent','different','zero-num','zero-den'),
             ('idle','copy','flip','mixed','no-shown'),(60,90,120,165)):
        gt,dt={'native':((1,1),(1,1)),'equivalent':((1250,24),(625,12)),
               'different':((1,2),(1,1)),'zero-num':((1,1),(0,1)),'zero-den':((1,0),(1,1))}[clock]
        d={'idle':[],'copy':[ev(1,21,10)],'flip':[ev(1,21,11,1)],'mixed':[ev(1,21,2),ev(4,21,3,1)],
           'no-shown':[ev(1,16,9),ev(2,17,9,0,7)]}[shape]
        p={'clock':clock,'shape':shape,'hz':hz};fixtures(p,[ev(0,3,100,200)],d,gt,dt)
        old,s=analyze(hz,True),analyze(hz)
        if clock not in ('native','equivalent'):
            want={'exit':1,'error':'trace: missing or incompatible capture timebase'};actual=s
        else:
            want=[sum(x[1]==21 for x in d),0 if shape!='mixed' else round(3*dt[0]/dt[1],3)]
            actual=[s['shown_frames'],s['frame_ms']['mean']]
        row(f'C/{clock}/{shape}/{hz}',p,want,actual,{'exit':old.get('exit',0),'shown':old.get('shown_frames')})
    # D: 100. Captured wrapping, empty slots and retained duration/counters versus the known appended stream.
    for ringtype,mix,period in itertools.product(('partial','exact','one-wrap','second-wrap','holes'),
          ('copy-only','flip-only','alternating','programming','vsync-only'),('zero-origin','high-origin','equal-tick','jitter')):
        size={'partial':4,'exact':8,'one-wrap':9,'second-wrap':19,'holes':13}[ringtype]; cap=8
        p={'ring':ringtype,'event_mix':mix,'time_pattern':period}
        items=[]
        for i in range(size):
            t={'zero-origin':i*8_000_000,'high-origin':(1<<55)+i*5_000_000,'equal-tick':(i//2)*8_000_000,
               'jitter':i*5_000_000+(i%2)*4_000_000}[period]
            k={'copy-only':21,'flip-only':21,'alternating':21,'programming':16+i%2,'vsync-only':24}[mix]
            b=int(mix=='flip-only' or mix=='alternating' and i%2)
            items.append((t,0 if ringtype=='holes' and i%3==0 else k,i,b,2 if k==24 else 0))
        fixtures(p,[],items,dcap=cap);s=analyze()
        keep=[x for x in items[-cap:] if x[1]]
        seen=[x for x in keep if x[1]==21];ticks=[x[0] for x in seen]; durs=[b-a for a,b in zip(ticks,ticks[1:])]
        want=[len(keep),int(size>cap),len(seen),sum(x[3] for x in seen),sum(x[1]==16 for x in keep),
              sum(x[1]==17 for x in keep),sum(x[1]==24 for x in keep),len(durs),
              round((max(ticks)-min(ticks))/1e9,6) if ticks else 0.0]
        actual=[s[k] for k in ('display_events','display_wrapped','shown_frames','flipped_frames','swap_submit_events',
                 'program_events','vsync_events')]+[s['frame_ms']['n'],s['duration_s']]
        row(f'D/{ringtype}/{mix}/{period}',p,want,actual)
    # E: 100. Run the PUBLIC paired-comparison entry point over two summaries emitted by the C binary.
    for condition,pair,style in itertools.product(('matched','geometry','source','panel','duration'),
        ('solid-shadow','solid-blur','shadow-blur','blur-solid','blur-shadow'),
        ('latched','copies','mixed','with-vsync')):
        left,right=pair.split('-'); p={'condition':condition,'effects':pair,'compositor_events':style}
        for side,effect,count in [('L',left,9),('R',right,5)]:
            step=4 if side=='L' else 8
            if side=='R' and condition=='duration':step=16
            d=[ev(i*step,21,i,int(style=='latched' or style in ('mixed','with-vsync') and i%2)) for i in range(count)]
            if style=='with-vsync':
                d+=[ev(i*8,24,i,0,2) for i in range(5)]
            opts={};fixtures(opts,[],sorted(d));s=analyze(120)
            p[side+'_display_sha256']=opts['display_sha256']
            fn=out/(side+'-summary.json');fn.write_text(json.dumps(s))
            spec={'effect':effect,'capture_id':side,'board':'TB322FC','system_commit':'f54fbf6c',
                  'graphics_commit':'13d1782c','display':'internal','mode_hz':120,'scale_percent':100,
                  'window_px':[1200,900],'interaction':'drag','duration_goal_s':0.032,
                  'evidence':'synthetic','summary':fn.name}
            if side=='R' and condition=='geometry':spec['window_px'][0]=1180
            if side=='R' and condition=='source':spec['graphics_commit']='different'
            if side=='R' and condition=='panel':spec['display']='external'
            (out/(side+'.json')).write_text(json.dumps(spec))
        proc=execute([sys.executable,'-B',ROOT/'y700_turnipmetal/lab.py','frame-profile',out/'L.json',out/'R.json'])
        if condition=='matched':
            want=[0,-125.0,4.0,8.0 if style=='with-vsync' else None,'synthetic']
            parsed=json.loads(proc.stdout) if proc.returncode==0 else {}
            actual=[proc.returncode,parsed.get('right_minus_left_shown_event_hz'),parsed.get('right_minus_left_frame_p95_ms'),
                    parsed.get('right',{}).get('active_vsync_mean_ms'),parsed.get('evidence')]
        else:
            why={'geometry':'unmatched capture setup: window_px','source':'unmatched capture setup: graphics_commit',
                 'panel':'unmatched capture setup: display','duration':'observed shown intervals differ by more than 25 percent'}[condition]
            want=[2,'frame-profile: '+why];actual=[proc.returncode,proc.stderr.strip()]
        row(f'E/{condition}/{pair}/{style}',p,want,actual)
    assert [x['round'] for x in rows]==list(range(1011,1511)) and len({x['name'] for x in rows})==500
    assert len({json.dumps(x['input'],sort_keys=True) for x in rows})==500
    info={'scope':'offline; compiled C CLI on synthetic input, not physical GPU, device or system',
          'source':sp.check_output(['git','-C',ROOT,'rev-parse','HEAD'],text=True).strip(),
          'base':BASE,'compiler':sp.check_output([cc,'--version'],text=True).splitlines()[0],
          'flags':flags,'asan_options':os.environ.get('ASAN_OPTIONS',''),'ubsan_options':os.environ.get('UBSAN_OPTIONS',''),
          'code_sha256':{str(p.relative_to(ROOT)):SHA(p.read_bytes()) for p in [ROOT/BENCH/'erhai-bench.c',
            ROOT/BENCH/'FrameTraceAnalyze.h',ROOT/'y700-macos/drivers/soc/frametrace/FrameTrace.h',HERE/'audit500.py',HERE/'compare.py',
            ROOT/'y700_turnipmetal/lab.py', ROOT/'y700_turnipmetal/v120/run.py']},
          'total':len(rows),'passed':sum(x['pass'] for x in rows),'failed':[x['round'] for x in rows if not x['pass']],
          'old_wrong_render':sum(x['prior_observed']!=x['expected'][:2] for x in rows[:100]),
          'old_accepted_incompatible_timebase':sum('exit' in x['expected'] and x['prior_observed']['exit']==0 for x in rows[200:300]),
          'rounds_sha256':SHA((out/'rounds.jsonl').read_bytes())}
    (out/'receipt.json').write_text(json.dumps(info,indent=2,sort_keys=True)+'\n')
    print(json.dumps(info,indent=2));return int(info['passed']!=500)
if __name__=='__main__':sys.exit(main())
