# SPDX-License-Identifier: LicenseRef-MITNC-1.1
import ctypes as C, json, os
from pathlib import Path
def run(c):
    S,system,out,stage,HERE,flags,cc,cxx,cmd,row,typed,U,db,A,B,actual=[c[k] for k in ('S','system','out','stage','HERE','flags','cc','cxx','cmd','row','typed','U','db','A','B','actual')]
    p=C.c_void_p
    def eq(t,x,y):row(t,'paired FC source + pinned ordinary provider, or identified source-stage control',x,y)
    # Compile both declarations together; C linker symbol existence is not type evidence.
    provider=S.D;old=S.read(S.ROOT,'y700-macos/'+S.AD,S.FCBASE).decode()
    def compare_types(decl,bad=False):
        test=out/('old-type.cpp' if bad else 'new-type.cpp')
        test.write_text('#include <stdint.h>\nusing kern_return_t=int;\nextern "C" {\n'+provider+'\n'+decl+'\n}\n')
        return cmd([cxx,'-std=c++17','-fsyntax-only',test],expected=int(bad))
    if S.OLD not in old:raise ValueError('missing historical control')
    msg=compare_types(S.OLD,True);eq('Historical FC declaration conflicts with current provider at compile time',('sm8750_rpmh_proxy_arc' in msg,'error:' in msg),(True,True))
    eq('Emitted FC declaration compiles against the same provider prototype',compare_types(S.D),'')
    # Link same public ordinary provider to both old-three-argument and repaired caller.
    # Retain the true implementations; replace the diagnostics/mock transport shim only.
    src=(HERE/'caller.inc').read_text()
    token='return ((1u<<nc++)&failmask)?1:0;'
    src=S.once(src,'extern "C" int sm8750_rpmh_proxy_arc','extern "C" int backend_vote(uint32_t,uint32_t,uint32_t);\nextern "C" void env_provider(unsigned,unsigned,unsigned);\nextern "C" int sm8750_rpmh_proxy_arc')
    src=S.once(src,token,'env_provider(1,1,!!((1u<<nc++)&failmask));return backend_vote(v,a,l);')
    cmd([cc,'-std=c11',*flags,'-Dsm8750_rpmh_proxy_arc=backend_vote','-x','c','-c','-I',out,'-I',stage/'host',HERE/'provider.inc','-o',out/'backend.o'])
    def link(kind,body):
        d=out/kind;d.mkdir();(d/'consumer.inc').write_text('bool soccpProxy(bool on) {'+body+'\n}\n');(d/'paired.cpp').write_text(src)
        cmd([cxx,'-std=c++17',*flags,'-shared','-Wl,-Bsymbolic','-I',stage/'fc','-I',d,'-I',out,d/'paired.cpp',out/'backend.o',out/'q.o','-o',d/'pair.so'])
        l=C.CDLL(str(d/'pair.so'))
        for n,rt,argv in [('reset_case',None,()),('reset_provider',None,()),('faults',None,(U,U,U)),('load_db',None,(p,U)),('apply_vote',C.c_int,(C.c_int,)),('observe',U,(U,)),('field',U,(U,U)),('occupied',U,()),('counters',U,(U,)),('raised',U,(U,U)),('backend_vote',C.c_int,(U,U,U)),('add_own',None,(U,U)),('env_provider',None,(U,U,U))]:typed(l,n,rt,*argv)
        return l
    up=S.read(system,S.AD,S.PIN).decode();prior=link('prior',S.body(up));now=link('candidate',S.body(actual))
    def reset(l,mask=0):
        l.reset_case();l.reset_provider();d=bytes(db());l.load_db(d,len(d));l.faults(0,0,mask)
    def rail(l):return (l.raised(A,0),l.raised(B,0),l.occupied())
    def trace(l):return [tuple(l.field(i,k) for k in range(3)) for i in range(l.observe(0))]
    def sequence(l,m):
        reset(l,m);return (l.apply_vote(1),l.apply_vote(0),l.apply_vote(0),rail(l),trace(l))
    acq=c['acq'];rel=c['rel']
    reset(now);eq('Integrated acquire reaches the real eight-slot aggregator',(now.apply_vote(1),rail(now)),(1,(2,3,2)))
    eq('Clean withdrawal removes both actual provider slots',(now.apply_vote(0),rail(now)),(1,(0,0,0)))
    reset(now);now.backend_vote(75,A,6);now.apply_vote(1);now.apply_vote(0);eq('SoCCP withdrawal does not release an independent voter',rail(now),(6,0,1))
    reset(now);now.add_own(B,9);now.apply_vote(1);eq('High HLOS MX vote survives integrated acquire/release',(now.counters(7),now.apply_vote(0),now.counters(7)),(9,1,9))
    eq('Prior three-arg caller falsely succeeds on retry while CX remains retained',sequence(prior,4),(1,0,1,(2,0,1),acq+rel))
    eq('Corrected caller retries only the failed CX release',sequence(now,4),(1,0,1,(0,0,0),acq+rel+[rel[0]]))
    eq('Prior caller also forgets an outstanding MX when CX release succeeds',sequence(prior,8),(1,0,1,(0,3,1),acq+rel))
    eq('MX-only retained handle can be retried even after CX was cleared',sequence(now,8),(1,0,1,(0,0,0),acq+rel+[rel[1]]))
    eq('Two failed withdrawals retain two independently retryable owners',sequence(now,12),(1,0,1,(0,0,0),acq+rel+rel))
    reset(now,4|16);now.apply_vote(1);now.apply_vote(0);before=now.observe(3);eq('Repeated release error prevents reacquisition from overwriting the pending handle',(now.apply_vote(1),now.observe(3)-before,rail(now),trace(now)[-1]),(0,0,(2,0,1),rel[0]))
    now.faults(0,0,0);eq('After recovery a new acquire clears old handle before issuing fresh votes',(now.apply_vote(1),trace(now)[-3:],rail(now)),(1,[rel[0]]+acq,(2,3,2)))
    # One request failed; only its sibling's successful proxy exists. Force the first
    # withdrawal of that sibling to fail too, then verify exact retry and isolation.
    observed=[]
    for f in (1|8,2|4):
        reset(now,f);now.backend_vote(75,A,1)
        first=now.apply_vote(1);held=rail(now);drop=now.apply_vote(0);pending=rail(now)
        retry=now.apply_vote(0);observed.append((first,held,drop,pending,retry,rail(now),trace(now)[-1]))
    eq('Either partially acquired rail can survive a failed withdrawal, be retried, and leave unrelated owner intact',observed,[
        (0,(1,3,2),0,(1,3,2),1,(1,0,1),rel[1]),
        (0,(2,0,2),0,(2,0,2),1,(1,0,1),rel[0])])
    def reason(fn):
        try:fn()
        except ValueError as e:return str(e)
        raise ValueError('control was unexpectedly accepted')
    b=(stage/'fc/board.toml').read_text()
    eq('Reject foreign FC carveout even if sensor and ADSP declarations agree',reason(lambda:S.board(b.replace('0x9ee00000','0x9ef00000'))),'not FC ADSP range')
    eq('Reject mismatched sensor reservation independently of valid ADSP declaration',reason(lambda:S.board(b.replace('["adspslpi", 0x9ee00000','["adspslpi", 0x9ef00000'))),'FC reservation mismatch')
    eq('Guard rejects old UINT_MAX release with otherwise correct three-argument shape',reason(lambda:S.check_caller(actual.replace('kPasSoccp, gMx.address, 0)','kPasSoccp, gMx.address, 0xffffffffu)'))),'rail, voter or release mismatch')
    eq('Guard rejects swapped power requests even though parameter types still compile',reason(lambda:S.check_caller(actual.replace('kPasSoccp, gCx.address, cx)','kPasSoccp, gCx.address, mx)'))),'rail, voter or release mismatch')
    second=out/'reproduced';again=S.stage(system,second)
    f=lambda root:{str(x.relative_to(root)):S.sha(x.read_bytes()) for x in root.rglob('*') if x.is_file()}
    eq('Second independent source export is byte-identical including complete manifest and notices',f(second),f(stage))
    eq('Existing output is refused without changing its contents',(reason(lambda:S.stage(system,second)),f(second)==f(stage)),('new external output required',True))
