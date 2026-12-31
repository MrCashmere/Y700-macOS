# SPDX-License-Identifier: LicenseRef-MITNC-1.1
"""Source-level host checks of the user's frame telemetry analyzer, not GPU measurements."""
import ctypes as C, os, json, subprocess as sp
from pathlib import Path
HERE=Path(__file__).resolve().parent
BASE='0cf0a10d1609b90449099c9ce27c41acef4d085c'
PATH='y700-macos/userland/bench/FrameTraceAnalyze.h'
RING='y700-macos/drivers/soc/frametrace/FrameTrace.h'
class E(C.Structure):_fields_=[('t',C.c_uint64)]+[(k,C.c_uint32) for k in ('kind','a','b','c')]
def run(ctx):
    out=ctx.out
    old=out/'historical'
    for p in (PATH,RING):
        f=old/p;f.parent.mkdir(parents=True,exist_ok=True);f.write_bytes(sp.check_output(['git','--no-replace-objects','-C',ctx.root,'show',BASE+':'+p]))
    def library(label,root):
        so=out/(label+'.so')
        argv=[os.environ.get('CC','cc'),'-std=c11','-O1','-Wall','-Wextra','-Werror','-fsanitize=undefined','-fno-sanitize-recover=all','-fPIC','-shared','-I',str((root/PATH).parent),str(HERE/'trace_probe.c'),'-o',str(so)]
        cp=sp.run(argv,stdout=sp.PIPE,stderr=sp.STDOUT)
        with (out/'build.log').open('ab') as f:f.write((' '.join(argv)+'\n').encode()+cp.stdout)
        cp.check_returncode();lib=C.CDLL(str(so));p=C.POINTER(E)
        lib.result.argtypes=[p,C.c_size_t,p,C.c_size_t,C.c_double,C.c_char_p];lib.result.restype=C.c_int
        lib.first.argtypes=[p,C.c_size_t,C.c_uint64,C.POINTER(C.c_uint64),C.POINTER(C.c_uint64)];lib.first.restype=C.c_int
        lib.unpack.argtypes=[p,C.c_uint32,C.c_uint64,C.POINTER(C.c_uint64),C.POINTER(C.c_int)];lib.unpack.restype=C.c_int
        return lib
    prior=library('prior',old);now=library('candidate',ctx.root)
    def row(i,title,got,want):ctx.row(i,title,[PATH,RING],got,want)
    ctx.scope='real portable userland frame analyzer; synthetic timebase/trace data, not physical FPS or latency'
    def e(ms,k,a=0,b=0,c=0,epoch=0):return E(epoch+int(ms*19200),k,a,b,c)
    def array(x):return (E*len(x))(*x)
    seq=0
    def analyze(g,d,hz=100,lib=now):
        nonlocal seq
        seq+=1;p=out/(f'summary-{seq:02d}.json')
        if lib.result(array(g),len(g),array(d),len(d),hz,os.fsencode(p)):raise ValueError('analyzer did not complete')
        return json.loads(p.read_bytes())
    def times(s):return [s['shown_frames'],s['frame_ms']['n'],s['duration_s'],s['avg_fps'],s['long_frames'],s['long_frame_pct']]
    # All numeric oracles below are independent closed-form arithmetic / source ABI semantics; never copied from observed output.
    d=[e(n,21,i,i%2) for i,n in enumerate((0,10,40))]
    row(319,'Relative captures beginning at tick zero keep both intervals (paired immutable pre-fix control)',
        [times(analyze([],d,lib=prior)),times(analyze([],d))],[[3,1,0.03,66.667,1,100.0],[3,2,0.04,50.0,1,50.0]])
    d=[e(n,21,epoch=(1<<56)+19) for n in (0,1,4,8)]
    s=analyze([],d);row(320,'High absolute tick origin preserves small inter-frame differences', [s['duration_s'],s['avg_fps'],s['frame_ms']['mean']],[0.008,375.0,2.667])
    d=[e(n,21,1,int(i!=1)) for i,n in enumerate((2,2,6))]
    s=analyze([],d);row(321,'Simultaneous copy and flip remain two shown events and one zero interval',[s['copied_frames'],s['flipped_frames'],s['frame_ms']['n'],s['frame_ms']['min'],s['frame_ms']['mean']],[1,2,2,0.0,2.0])
    s=analyze([],[e(n,21) for n in (1,21,42)]);row(322,'Exactly two refresh periods is not long; the adjacent greater duration is',[s['long_frame_threshold_ms'],s['long_frames'],s['long_frame_pct']],[20.0,1,50.0])
    d=[e(1+sum(range(1,i+1)),21) for i in range(101)]
    s=analyze([],d);row(323,'Frame distribution reports lower-order empirical quantiles and the independent mean', s['frame_ms'],{'n':100,'min':1.0,'p50':50.0,'p95':95.0,'p99':99.0,'max':100.0,'mean':50.5})
    g=[e(1,3,150,999,65536),e(2,3,420,700),e(3,3,600,100),e(4,3,150,0,65536)]
    s=analyze(g,[]);row(324,'Mixed vote and measured frequency samples use different busy and frequency denominators',[s['gpu_freq_samples'],s['gpu_avg_busy_permille'],s['gpu_freq_mhz']['n'],s['gpu_freq_mhz']['mean']],[2,400.0,4,330.0])
    s=analyze([e(1,3,400,0,65536)],[]);row(325,'A vote-only capture reports no measured GPU utilization but retains a requested clock',[s['gpu_freq_samples'],s['gpu_avg_busy_permille'],s['gpu_freq_mhz']['max']],[0,0.0,400.0])
    d=[e(1,16,17),e(6,16,17),e(8,17,17,0,2),e(11,21,2)]
    s=analyze([],d);row(326,'Reused swap ID attributes submit latency to the nearest preceding submission',[s['submit_to_program_ms']['mean'],s['submit_to_shown_ms']['mean']],[2.0,5.0])
    d=[e(i,16,i) for i in range(1,66)]+[e(66,17,1,0,7),e(67,21,7),e(68,17,2,0,8),e(69,21,8)]
    s=analyze([],d);row(327,'When 65 submit IDs cross the 64-slot cache, the oldest is not misattributed to the next',[s['submit_to_program_ms']['n'],s['submit_to_program_ms']['mean'],s['program_to_shown_ms']['n']],[1,66.0,2])
    d=[e(i,17,i,0,i) for i in range(1,66)]+[e(67,21,1),e(68,21,2)]
    s=analyze([],d);row(328,'Evicted content still counts as shown but contributes no invented program latency',[s['shown_frames'],s['program_to_shown_ms']['n'],s['program_to_shown_ms']['mean']],[2,1,66.0])
    d=[e(1,17,9,0,3),e(3,18,3),e(8,18,3),e(10,19,3),e(12,21,3)]
    s=analyze([],d);row(329,'Duplicate completion does not shift the first fence-ready timestamp',[s['fence_wait_ms']['mean'],s['fence_to_flip_ms']['mean']],[2.0,7.0])
    d=[e(1,17,9,0,4),e(3,19,4),e(7,20,4,0,120),e(9,21,4,0)]
    s=analyze([],d);row(330,'Completed unlatched call contributes flip call time, not hardware latch microseconds',[s['flip_latch_ms']['mean'],s['dpu_latch_us']['n'],s['copied_frames']],[4.0,0,1])
    d=[e(2,17,8,0,31),e(4,17,9,0,32),e(5,18,31),e(6,18,32),e(7,19,32),e(9,21,32),e(11,19,31),e(13,21,31)]
    s=analyze([],d);row(331,'Interleaved content generations retain their own fence-to-flip intervals',[s['fence_to_flip_ms']['min'],s['fence_to_flip_ms']['max'],s['program_to_shown_ms']['mean']],[1.0,6.0,8.0])
    def find(d,start):
        a=C.c_uint64(99);b=C.c_uint64(99);r=now.first(array(d),len(d),start*19200,C.byref(a),C.byref(b));return [r,a.value//19200,b.value//19200]
    row(332,'A shown event without any preceding submission does not borrow the next one',find([e(3,21),e(4,16)],2),[1,3,0])
    row(333,'First-shown search excludes matching-tick events and preserves the earliest later submit',find([e(3,21),e(3,16),e(4,16),e(5,16),e(6,21)],3),[1,6,4])
    def unpack(d,n):
        t=(C.c_uint64*max(1,len(d)))();w=C.c_int();count=now.unpack(array(d),len(d),n,t,C.byref(w));return [count,w.value,[x//19200 for x in t[:count]]]
    row(334,'Wrapped capture omits empty slots then time-orders surviving samples',unpack([e(8,21),e(0,0),e(10,16),e(2,16)],7),[3,1,[2,8,10]])
    row(335,'Exactly full first lap and partial lap differ from a wrap; unwritten tail ignored',
        [unpack([e(4,16),e(2,16),e(9,16)],3),unpack([e(4,16),e(2,16),e(9,16)],2)],[[3,0,[2,4,9]],[2,0,[2,4]]])
    g=[e(2,1,6),e(4,2,6,4),e(5,1,6),e(9,2,6,5,1)];d=[e(6,17,2,6,7),e(10,21,7)]
    s=analyze(g,d);row(336,'Recycled GPU fence excludes old retire and measures the newest preceding same-ID submit',[s['gpu_render_ms']['n'],s['gpu_render_ms']['mean'],s['gpu_retire_polled']],[1,4.0,1])
    g=[e(2,1,8),e(5,2,10,8)];d=[e(3,17,2,8,7),e(8,21,7)]
    s=analyze(g,d);row(337,'Retire lower endpoint is exclusive; an unrelated completed range cannot fabricate frame time',[s['gpu_render_ms']['n'],s['gpu_retire_irq'],s['program_to_shown_ms']['mean']],[0,1,5.0])
    g=[e(2,1,9),e(3,2,7,6),e(8,2,10,7)];d=[e(4,17,4,9,19),e(10,21,19)]
    s=analyze(g,d);row(338,'Multi-fence retirement reports render time but withholds unverifiable overlap/tail decomposition',[s['gpu_render_ms']['mean'],s['gpu_prior_overlap_ms']['n'],s['gpu_final_tail_ms']['n']],[6.0,0,0])
