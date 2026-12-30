# SPDX-License-Identifier: LicenseRef-MITNC-1.1
"""Offline functional checks of emitted FC ordinary power source. No hardware interfaces."""
import argparse, ctypes as C, hashlib, json, os, platform, re, struct, subprocess as sp, sys
from pathlib import Path
HERE=Path(__file__).resolve().parent
sys.path.insert(0,str(HERE.parent/'adsp'))
import stage as S
U=C.c_uint32
class Resource(C.Structure):_fields_=[('address',U),('levels',C.c_uint16*16),('count',U)]
class Layout(C.Structure):_fields_=[(n,U) for n in 'stride cmdstride irq clear wait ctrl status enable msg addr data'.split()]
class Write(C.Structure):_fields_=[('offset',U),('value',U)]
def db(entries=((b'cx.lvl',0x32110,[0,88,105]),(b'mx.lvl',0x45324,[0,77,115,255])),size=1024,slave=0):
    b=bytearray(size);struct.pack_into('<I',b,4,0x0c0330db)
    for i in range(slave):struct.pack_into('<H',b,8+16*i,2)
    struct.pack_into('<HHHH',b,8+16*slave,4,0,256,len(entries))
    o=0
    for i,(name,addr,levels) in enumerate(entries):
        at=144+i*24;b[at:at+8]=name.ljust(8,b'\0')
        struct.pack_into('<IHH',b,at+16,addr,len(levels)*2,o)
        for lev in levels:struct.pack_into('<H',b,400+o,lev);o+=2
    return b

def typed(lib,name,out,*args):
    f=getattr(lib,name);f.argtypes=args;f.restype=out;return f

def main():
    a=argparse.ArgumentParser(description=__doc__)
    for n in ('system','out'):a.add_argument('--'+n,required=True,type=Path)
    a.add_argument('--through',type=int,choices=[230,250,270,290,310],default=310)
    args=a.parse_args();system=args.system.resolve();out=args.out
    if out.is_symlink() or out.exists() or any(out.resolve().is_relative_to(r) for r in (S.ROOT,system)):raise ValueError('new external output required')
    ref={k:S.git(S.ROOT,'rev-parse',rev).decode().strip() for k,rev in [('commit','HEAD'),('tree','HEAD^{tree}')]}
    if S.git(S.ROOT,'status','--porcelain','--untracked-files=all'):raise ValueError('dirty source checkout')
    out.mkdir(parents=True);out=out.resolve();stage=out/'source';manifest=S.stage(system,stage)
    def cmd(args,expected=0):
        cp=sp.run(args,stdout=sp.PIPE,stderr=sp.STDOUT,timeout=90)
        with (out/'compiler.log').open('ab') as log:log.write(('$ '+' '.join(map(str,args))+'\n').encode()+cp.stdout)
        if expected==0 and cp.returncode or expected and not cp.returncode:raise ValueError(('unexpected compiler exit',cp.returncode))
        return cp.stdout.decode(errors='replace')
    fc=stage/'fc'
    actual=(fc/'Sm8750Adsp.cpp').read_text()
    (out/'consumer.inc').write_text('bool soccpProxy(bool on) {'+S.body(actual)+'\n}\n')
    (out/'ident.inc').write_text(re.search(r'constexpr uint32_t kPasSoccp = \d+,',actual)[0][:-1]+';\n')
    flags=['-O1','-g','-fPIC','-Wall','-Wextra','-Werror','-fsanitize=undefined','-fno-sanitize-recover=all']
    cc=os.environ.get('CC','cc');cxx=os.environ.get('CXX','c++')
    cmd([cc,'-std=c11',*flags,'-c',fc/'QcomRpmh.c','-o',out/'q.o'])
    cmd([cxx,'-std=c++17',*flags,'-shared','-I',fc,'-I',out,'-x','c++',HERE/'caller.inc','-x','none',out/'q.o','-o',out/'caller.so'])
    lib=C.CDLL(str(out/'caller.so')); p=C.c_void_p
    for n,rt,argv in [('reset_case',None,()),('faults',None,(U,U,U)),('load_db',None,(p,U)),('apply_vote',C.c_int,(C.c_int,)),('observe',U,(U,)),('field',U,(U,U))]:typed(lib,n,rt,*argv)
    def init(entries=None,a=0,r=0,mask=0):
        lib.reset_case();d=db() if entries is None else db(entries);lib.load_db(bytes(d),len(d));lib.faults(a,r,mask)
    def calls():return [tuple(lib.field(i,k) for k in range(3)) for i in range(lib.observe(0))]
    def obs():return tuple(lib.observe(i) for i in range(6))
    take=lambda:lib.apply_vote(1);free=lambda:lib.apply_vote(0)
    A,B=0x32110,0x45324
    acq=[(51,A,2),(51,B,3)];rel=[(51,A,0),(51,B,0)]
    rows=[]
    def row(title,source,got,want):
        i=211+len(rows)
        if got!=want:raise AssertionError((i,title,got,want))
        raw=json.dumps({'actual':got,'expected':want},ensure_ascii=False,separators=(',',':')).encode()
        import gzip
        log=out/('R%d.json.gz'%i);log.write_bytes(gzip.compress(raw,mtime=0))
        record=dict(id=i,title=title,source=source,status='PASS',log_sha256=S.sha(log.read_bytes()))
        if len(raw)<=640:record.update(actual=got,expected=want)
        rows.append(record)
        print('R%d PASS %s'%(i,title),flush=True)
    def caller(title,got,want):row(title,'staged FC soccpProxy + real QcomRpmh.c, mock allocator/read/transport',got,want)
    init();caller('Cold release does not read cmd-db or emit votes',(free(),obs()),(1,(0,0,0,0,0,0)))
    init(a=1);caller('Allocation failure leaves both rail names empty',(take(),obs()),(0,(0,1,0,0,0,0)))
    init(r=1);caller('Read failure frees its one temporary buffer',(take(),obs()),(0,(0,1,1,1,0,0)))
    init([(b'mx.lvl',B,[0,3])]);caller('Missing CX prevents both votes',(take(),calls()),(0,[]))
    init([(b'cx.lvl',A,[0,4])]);caller('Missing MX clears the earlier CX lookup',(take(),obs()[4:]),(0,(0,0)))
    init([(b'cx.lvl',A,[]),(b'mx.lvl',B,[0,4])]);caller('CX without a voltage table fails before sending',(take(),calls()),(0,[]))
    init([(b'cx.lvl',A,[0,4]),(b'mx.lvl',B,[])]);caller('MX without a table leaves no release outstanding',(take(),free(),calls()),(0,1,[]))
    init();caller('Both rail addresses and independently selected top indices',(take(),calls()),(1,acq))
    init([(b'mx.lvl',B,[0,2]),(b'cx.lvl',A,[0,2,3,4])]);caller('DB record order cannot swap CX/MX semantics',(take(),calls()),(1,[(51,A,3),(51,B,1)]))
    init([(b'cx.lvl',A,[0,5,8,0,99]),(b'mx.lvl',B,[0,12,16,17,0])]);caller('Zero-padded levels never select garbage after the terminator',(take(),calls()),(1,acq))
    init(mask=1);caller('First send failure still attempts second rail and reports failure',(take(),calls()),(0,acq))
    init(mask=2);caller('Second send failure retains the discovered pair until cleanup',(take(),obs()[4:]),(0,(A,B)))
    init(mask=3);caller('Both failed sends can be followed by explicit two-rail cleanup',(take(),free(),calls()),(0,1,acq+rel))
    init();caller('Release uses zero on both rails under the same owner',(take(),free(),calls()),(1,1,acq+rel))
    init(mask=4);caller('First release error is reported and does not suppress MX cleanup',(take(),free(),calls()),(1,0,acq+rel))
    init(mask=8);caller('Second release error reported even though first succeeded',(take(),free(),calls()),(1,0,acq+rel))
    init();caller('Successful release clears both stored resources',(take(),free(),obs()[4:]),(1,1,(0,0)))
    init();caller('Second release of an idle pair is a no-op',(take(),free(),free(),calls()),(1,1,1,acq+rel))
    init();take();free();d=db([(b'cx.lvl',B,[0,2]),(b'mx.lvl',A,[0,1,2])]);lib.load_db(bytes(d),len(d));caller('Reacquire resolves moved/reordered resources anew',(take(),calls()[-2:]),(1,[(51,B,1),(51,A,2)]))
    init(r=1);take();lib.faults(0,0,0);caller('Transient lookup/read failure does not poison the next acquire',(take(),calls(),obs()[1:4]),(1,acq,(2,2,2)))
    ctx=globals() | locals()
    for k,last in [('provider',250),('database',270),('request',290),('pairing',310)]:
        if args.through>=last:
            import importlib;importlib.import_module(k+'_rounds').run(ctx)
    if [r['id'] for r in rows]!=list(range(211,args.through+1)):raise ValueError('wrong round inventory')
    if S.git(S.ROOT,'rev-parse','HEAD').decode().strip()!=ref['commit'] or S.git(S.ROOT,'status','--porcelain','--untracked-files=all'):raise ValueError('source changed during replay')
    result={'tested':ref,'pins':{'FC':S.FCBASE,'system':S.PIN},'board':'TB322FC','scope':'host offline only','device':'NOT RUN',
      'compiler':sp.check_output([cxx,'--version'],text=True).splitlines()[0],'python':platform.python_version(),
      'manifest_sha256':S.sha((stage/'manifest.json').read_bytes()),'compiled_inputs':{q.name:S.sha(q.read_bytes()) for q in [out/'consumer.inc',out/'ident.inc',stage/'host/provider-helpers.inc',fc/'QcomRpmh.c',fc/'QcomRpmh.h']},
      'probe_source_digests':{str(q.relative_to(out)):S.sha(q.read_bytes()) for q in sorted(out.rglob('*.inc')) if 'source' not in q.parts},
      'raw_compiler_sha256':S.sha((out/'compiler.log').read_bytes()),'rows':rows}
    (out/'result.json').write_text(json.dumps(result,ensure_ascii=False,sort_keys=True,indent=2)+'\n')
    print('PASS',len(rows),'distinct rounds; no target/device')
if __name__=='__main__':main()
