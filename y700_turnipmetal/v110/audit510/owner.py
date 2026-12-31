# SPDX-License-Identifier: LicenseRef-MITNC-1.1
"""Actual emitted helper, mock transport. Outer boundary/pending owner are host models, NOT integrated."""
import ctypes as C, os, sys, re, subprocess as sp, hashlib
from pathlib import Path
H=Path(__file__).resolve().parent
def run(c):
    v=c.root/'y700_turnipmetal/v110';sys.path.insert(0,str(v/'adsp'))
    import stage as s
    import importlib.util
    spec=importlib.util.spec_from_file_location('prior310helpers',v/'audit310/run.py');m=importlib.util.module_from_spec(spec);spec.loader.exec_module(m)
    out=c.out;stage=out/'source';manifest=s.stage(c.system,stage);fc=stage/'fc';full=(fc/'Sm8750Adsp.cpp').read_text()
    # Bind the model to the actual observed two discarded return sites; compile NEITHER site nor its containing code.
    if full.count('(void)soccpProxy(false);')!=2:raise ValueError('outer release has changed; inspect and revise fixture')
    (out/'consumer.inc').write_text('bool soccpProxy(bool on) {'+s.body(full)+'\n}\n')
    (out/'ident.inc').write_text(re.search(r'constexpr uint32_t kPasSoccp = \d+,',full)[0][:-1]+';\n')
    flags=['-O1','-Wall','-Wextra','-Werror','-fPIC','-fsanitize=undefined','-fno-sanitize-recover=all']
    cc=os.getenv('CC','cc');cxx=os.getenv('CXX','c++')
    for argv in ([cc,'-std=c11',*flags,'-c',fc/'QcomRpmh.c','-o',out/'q.o'],
                 [cxx,'-std=c++17',*flags,'-shared','-I',fc,'-I',out,'-x','c++',v/'audit310/caller.inc','-x','none',out/'q.o','-o',out/'owner.so']):
        res=sp.run(argv,stdout=sp.PIPE,stderr=sp.STDOUT,timeout=60)
        with (out/'build.log').open('ab') as f:f.write((' '.join(map(str,argv))+'\n').encode()+res.stdout)
        res.check_returncode()
    lib=C.CDLL(str(out/'owner.so'));u=C.c_uint32
    for n,rt,args in [('reset_case',None,()),('faults',None,(u,u,u)),('load_db',None,(C.c_void_p,u)),('apply_vote',C.c_int,(C.c_int,)),('observe',u,(u,)),('field',u,(u,u))]:m.typed(lib,n,rt,*args)
    names=['y700_turnipmetal/v110/adsp/stage.py','y700-macos/'+s.AD,'y700_turnipmetal/v110/audit310/caller.inc']
    def row(i,title,got,want):c.row(i,title,names,got,want)
    A,B=0x32110,0x45324
    def setup(mask):
        lib.reset_case();d=bytes(m.db());lib.load_db(d,len(d));lib.faults(0,0,mask);assert lib.apply_vote(1)
    def pending():return [int(bool(lib.observe(4))),int(bool(lib.observe(5)))]
    def n():return lib.observe(0)
    def drop():return bool(lib.apply_vote(0))
    # Deliberately serialize in this fixture. No automatic retimer, platform callback, driver dispatch, or device.
    class Owner:
        def __init__(self):self.attempts=0;self.reports=[];self.pending=False;self.closed=False
        def close(self):
            if self.closed:return
            self.closed=True;self.attempt()
        def attempt(self):
            self.attempts+=1;self.pending=not drop()
            self.reports.append('pending' if self.pending else 'cleared')
        def tick(self,related=True):
            if related and self.closed and self.pending and self.attempts<2:self.attempt()
        def summary(self):return [self.attempts,self.reports,pending(),n()]
    c.scope='FC generated normal helper, mock allocation/transport, explicitly modeled outer disposition; neither target nor driver retry integration'
    # Compile-free observation of the two exact outer call sites is combined with replay
    # of their only shared ordinary action. Do not execute or model the containing startup.
    def legacy_disposition(result):
        drop()  # both historical caller sites discard this boolean
        return result
    observed=[]
    for outer_status,failmask in (('completed',4),('earlier-operation-failed',8)):
        setup(failmask)
        observed.append([legacy_disposition(outer_status),pending(),n()])
    row(311,'Both observed outer exits discard cleanup status; each retains a different unpaid rail in the isolated replay',
        [full.count('(void)soccpProxy(false);'),observed],
        [2,[['completed',[1,0],4],['earlier-operation-failed',[0,1],4]]])
    setup(0);o=Owner();o.close();o.tick();o.close()
    row(312,'Successful close does not arm callback and duplicate close is idempotent',o.summary(),[1,['cleared'],[0,0],4])
    setup(4);o=Owner();o.close();o.tick(False);snap=o.summary();o.tick()
    row(313,'Unrelated event cannot consume the pending owner budget; matching follow-up can',
        [snap[0],snap[2:],o.summary()],[1,[[1,0],4],[2,['pending','cleared'],[0,0],5]])
    setup(8);o=Owner();o.tick();before=n();o.close();hold=n();o.close()
    row(314,'Notifications before close and replayed close cannot steal the single deferred attempt',
        [before,hold,n(),o.attempts,pending()],[2,4,4,1,[0,1]])
    setup(12|16);o=Owner();o.close();o.tick();o.tick()
    row(315,'Retry returning partial progress retains one owner and truthfully reports exhaustion',o.summary(),[2,['pending','pending'],[1,0],6])
    setup(4|16);o=Owner();o.close()
    for _ in range(1024):o.tick()
    row(316,'Persistent failure under an event burst has exactly two observable dispositions and no spin',o.summary(),[2,['pending','pending'],[1,0],5])
    setup(4|16);o=Owner();o.close();o.tick();lib.faults(0,0,0);o.tick();snap=n();was=pending()
    row(317,'Late transport recovery after retry exhaustion is not silently advertised as successful',
        [was,snap,drop(),pending(),n()],[ [1,0],5,True,[0,0],6])
    # Counterexample to adding a naive asynchronous retry: another episode has
    # already drained the old pending vote and taken a fresh pair. A stale callback
    # must not release that fresh pair. Generation check is a HOST DESIGN CONTROL ONLY.
    def stale(use_generation):
        setup(8);original=Owner();original.close()
        previous=1;current=2
        assert lib.apply_vote(1)
        before=pending();calls=n()
        if not use_generation or previous==current:original.tick()
        return [before,pending(),n()-calls]
    row(318,'A stale deferred callback would withdraw the new episode; modeled ownership generation prevents both withdrawals',
        [stale(False),stale(True)],[[[1,1],[0,0],2],[[1,1],[1,1],0]])
