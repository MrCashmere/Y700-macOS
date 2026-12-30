# SPDX-License-Identifier: LicenseRef-MITNC-1.1
import ctypes as C
def run(c):
    lib,typed,U,L,W,row=[c[k] for k in ('lib','typed','U','Layout','Write','row')]
    layout=typed(lib,'qcom_rsc_layout',L,U)
    active=typed(lib,'qcom_rpmh_active_request',U,C.POINTER(L),U,C.POINTER(U),C.POINTER(U),U,C.POINTER(W),U)
    finish=typed(lib,'qcom_rpmh_finish',U,C.POINTER(L),U,C.POINTER(W),U)
    regs=lambda x:tuple(getattr(x,n) for n,t in L._fields_)
    expected2=(672,20,4,8,16,20,24,28,48,52,56);expected3=(672,24,4,8,32,36,40,44,52,56,60)
    sentinel=0xaac47711;A=[0x13572468,0x98765432,0x1234567a,0x40102030];V=[0xffffffff,0,0x67452301,0x33330000]
    def trial(major,t,n,cap=32,end=False):
        l=layout(major<<16);w=(W*32)(*(W(sentinel,sentinel) for _ in range(32)))
        sz=finish(C.byref(l),t,w,cap) if end else active(C.byref(l),t,(U*4)(*A),(U*4)(*V),n,w,cap)
        return sz,[(v.offset,v.value) for v in w]
    def r(t,actual,want):row(t,'emitted FC QcomRpmh.c (pure command-description generation only; no register writes)',actual,want)
    r('Legacy major 0–2 select the complete legacy layout',[regs(layout(i<<16)) for i in (0,1,2)],[expected2]*3)
    r('Modern major 3,4,255 select the complete modern layout',[regs(layout(i<<16)) for i in (3,4,255)],[expected3]*3)
    r('Unrelated ID bytes cannot select a different register generation',[[regs(layout((i<<16)|bits)) for bits in (0xffff,0xff000000,0xff00ffff)] for i in (2,3)],[[expected2]*3,[expected3]*3])
    r('Empty batch returns no command and leaves entire output alone',trial(3,1,0),(0,[(sentinel,sentinel)]*32))
    r('Five commands exceed the encoder contract without partial output',trial(2,4,5),(0,[(sentinel,sentinel)]*32))
    r('One-word-short capacity is refused for every supported command count',[trial(3,0,n,n*3+5) for n in range(1,5)],[(0,[(sentinel,sentinel)]*32)]*4)
    r('Exact-fit capacity emits only the declared number of words',[(s,w[s:]) for s,w in [trial(2,2,n,n*3+6) for n in range(1,5)]],[(3*n+6,[(sentinel,sentinel)]*(32-3*n-6)) for n in range(1,5)])
    both=[(i,t,n,trial(i,t,n)[1],expected3 if i==3 else expected2) for i in (2,3) for t in range(7) for n in range(1,5)]
    r('Control-clear precedes reprogramming and moves with chosen TCS', [w[0] for i,t,n,w,e in both],[(672*t+e[5],0) for i,t,n,w,e in both])
    r('IRQ-clear is global and selects exactly the TCS bit', [w[1] for i,t,n,w,e in both],[(8,2**t) for i,t,n,w,e in both])
    r('Every command describes acknowledged 4-byte write',[[w[2+3*k] for k in range(n)] for i,t,n,w,e in both],[[(672*t+e[8]+k*e[1],0x10108) for k in range(n)] for i,t,n,w,e in both])
    r('Physical address payload order tracks the incoming array',[[w[3+3*k] for k in range(n)] for i,t,n,w,e in both],[[(672*t+e[9]+k*e[1],A[k]) for k in range(n)] for i,t,n,w,e in both])
    r('Data words retain their unsigned values and are not reordered',[[w[4+3*k] for k in range(n)] for i,t,n,w,e in both],[[(672*t+e[10]+k*e[1],V[k]) for k in range(n)] for i,t,n,w,e in both])
    r('Wait-for-completion mask contains precisely the active command slots',[w[2+3*n] for i,t,n,w,e in both],[(672*t+e[4],(1<<n)-1) for i,t,n,w,e in both])
    r('Command-enable is emitted after wait mask and before active mode',[w[3+3*n] for i,t,n,w,e in both],[(672*t+e[7],(1<<n)-1) for i,t,n,w,e in both])
    r('Control first selects active mode without trigger and then sets trigger',[w[4+3*n:6+3*n] for i,t,n,w,e in both],[[(672*t+e[5],1<<16),(672*t+e[5],(1<<16)|(1<<24))] for i,t,n,w,e in both])
    r('Finish below capacity three cannot publish partial cleanup', [trial(3,2,0,k,True) for k in range(3)],[(0,[(sentinel,sentinel)]*32)]*3)
    done=[(t,trial(i,t,0,3,True),expected3 if i==3 else expected2) for i in (2,3) for t in range(7)]
    r('Finish first acknowledges only the completed TCS interrupt',[w[0] for t,(s,w),e in done],[(8,2**t) for t,(s,w),e in done])
    r('Finish clears only the per-TCS control and command-enable registers',[w[1:3] for t,(s,w),e in done],[[(672*t+e[5],0),(672*t+e[7],0)] for t,(s,w),e in done])
    r('Finish returns three writes and preserves caller tail',[(s,w[3:]) for t,(s,w),e in done],[(3,[(sentinel,sentinel)]*29)]*len(done))
    # Compare local register-address sets of complete transactions on distinct TCS instances; exclude shared IRQ clear.
    sets=[{o for o,v in trial(3,t,4)[1][:18]}-{8} for t in range(7)]
    r('All seven modeled TCS command/control banks stay disjoint',[[len(sets[t]&sets[u]) for u in range(t)] for t in range(7)],[[0]*t for t in range(7)])
