# SPDX-License-Identifier: LicenseRef-MITNC-1.1
"""Pair the FC source caller with the pinned ordinary RPMh provider contract. No target build."""
import argparse, hashlib, json, os, re, subprocess, tempfile, tomllib
from pathlib import Path

HERE=Path(__file__).resolve().parent
ROOT=HERE.parents[2]
FCBASE='08b245f1e1c1708569c326307177928b47212013'
PIN='7e6ee045c7da64aacc8f24fb7ec8e6a7ea2e34e0'
AD='drivers/soc/power/Sm8750Power/Sm8750Adsp.cpp'
BOARD='boards/erhai/board.toml'
K='kernel/patches/xnu-12377.121.6/'
P='local/arm64-keep-a-rail-s-proxy-votes-when-the-HLOS-votes-again.patch'
D='kern_return_t sm8750_rpmh_proxy_arc(uint32_t voter, uint32_t addr, uint32_t level);'
OLD=D.replace('uint32_t voter, ','')
sha=lambda b:hashlib.sha256(b).hexdigest()
def git(repo,*args):
    return subprocess.check_output(['git','--no-replace-objects','-C',repo,*args],
       env=dict(os.environ,GIT_NO_LAZY_FETCH='1',GIT_ALLOW_PROTOCOL='',GIT_OPTIONAL_LOCKS='0'))

def read(repo,path,ref):
    data=git(repo,'show',ref+':'+path)
    if (repo/path).is_symlink() or (repo/path).read_bytes()!=data: raise ValueError('source differs: '+path)
    return data

def once(s,a,b):
    if s.count(a)!=1: raise ValueError('missing or ambiguous source token '+a)
    return s.replace(a,b)

def body(s):
    return s.split('bool soccpProxy(bool on) {',1)[1].split('\n}\n',1)[0]
def check_caller(s):
    if s.count(D)!=1 or s.count('sm8750_rpmh_proxy_arc(')!=5: raise ValueError('caller arity/inventory')
    if 'constexpr uint32_t kPasSoccp = 51,' not in s: raise ValueError('SoCCP voter identity')
    calls=re.findall(r'sm8750_rpmh_proxy_arc\(([^()]*)\)',body(s))
    if calls!=['kPasSoccp, gCx.address, 0','kPasSoccp, gMx.address, 0','kPasSoccp, gCx.address, cx','kPasSoccp, gMx.address, mx']:
        raise ValueError('rail, voter or release mismatch')
def repair_release(s):
    # Clean up only owned handles. Keep a failed withdrawal available for an
    # explicit retry; never overwrite one on the next acquisition.
    a='if (!gCx.address) return true;\n        const kern_return_t cx = sm8750_rpmh_proxy_arc(kPasSoccp, gCx.address, 0), mx = sm8750_rpmh_proxy_arc(kPasSoccp, gMx.address, 0);'
    b='if (!gCx.address && !gMx.address) return true;\n        const kern_return_t cx = gCx.address ? sm8750_rpmh_proxy_arc(kPasSoccp, gCx.address, 0) : 0,\n                            mx = gMx.address ? sm8750_rpmh_proxy_arc(kPasSoccp, gMx.address, 0) : 0;'
    s=once(s,a,b)
    s=once(s,'        gCx = {}; gMx = {};\n        return !cx && !mx;', '        if (!cx) gCx = {};\n        if (!mx) gMx = {};\n        return !cx && !mx;')
    s=once(s,'\n    struct CmdDbCopy {','\n    if ((gCx.address || gMx.address) && !soccpProxy(false)) return false;\n    struct CmdDbCopy {')
    check_caller(s)
    return s
def adapt(old,reference):
    check_caller(reference)
    out=once(old,OLD,D)
    # Replace only ordinary rail calls (neither image handling nor firmware).
    for r in ('Cx','Mx'):
        for a,b in [('0xffffffffu','0'),(r.lower(),r.lower())]:
            out=once(out,'sm8750_rpmh_proxy_arc(g'+r+'.address, '+a+')','sm8750_rpmh_proxy_arc(kPasSoccp, g'+r+'.address, '+b+')')
    before=old.split('// CX and MX at their highest level',1)[1].split('bool soccpProxy',1)[0]
    after=reference.split('// CX and MX at their highest level',1)[1].split('bool soccpProxy',1)[0]
    out=once(out,'// CX and MX at their highest level'+before,'// CX and MX at their highest level'+after)
    check_caller(out)
    if body(out)!=body(reference): raise ValueError('ordinary caller diverges from fixed provider cohort')
    return repair_release(out)
def board(s):
    b=tomllib.loads(s); a=b['adsp']
    if (a['image_base'],a['image_size'])!=(0x9ee00000,0x03a80000): raise ValueError('not FC ADSP range')
    entries=[r for r in b['sensors']['reserved'] if r[0]=='adspslpi']
    if entries!=[['adspslpi',a['image_base'],a['image_size']]]: raise ValueError('FC reservation mismatch')
    return entries[0][1:]
def provider(series,patch):
    ss=series.splitlines()
    if ss.count(P)!=1 or ss.index(P)<=ss.index('local/arm64-hold-the-SoCCP-s-bus-path-asleep-until-it-parks-in-D3.patch'):
        raise ValueError('provider patch order')
    if ('+'+D not in patch.splitlines() or '+sm8750_rpmh_proxy_arc(uint32_t voter, uint32_t addr, uint32_t level)' not in patch.splitlines()
        or '+sm8750_rpmh_proxy_arc(uint32_t voter __unused, uint32_t addr __unused, uint32_t level __unused)' not in patch.splitlines()):
        raise ValueError('provider implementation, fallback or header arity')
    # Positive side of the fixed ordinary source patch, including unchanged context.
    post='\n'.join(x[1:] for x in patch.splitlines() if x.startswith((' ','+')) and not x.startswith('+++'))
    def take(match):return post.split(match,1)[1].split('\n}',1)[0]+'\n}'
    compiled=[]
    for rt,n in [('static inline uint32_t','sm8750_rpmh_raised'),('static inline uint32_t','sm8750_rpmh_own_vote'),('static inline struct sm8750_rpmh_proxy *','sm8750_rpmh_proxy_slot')]:
        anchor=rt+'\n'+n+'('
        if post.count(anchor)!=1:raise ValueError('provider helper missing/ambiguous '+n)
        compiled.append(anchor+take(anchor))
    return '\n'.join(compiled)+'\n'

def stage(system,out):
    system=system.resolve(strict=True)
    if git(system,'rev-parse','HEAD').decode().strip()!=PIN: raise ValueError('wrong system pin')
    if out.is_symlink() or out.exists() or any(out.resolve().is_relative_to(r) for r in (ROOT,system)):raise ValueError('new external output required')
    u=lambda rel:read(system,rel,PIN)
    f=lambda rel:read(ROOT,'y700-macos/'+rel,FCBASE)
    source,up=f(AD),u(AD)
    bs=f(BOARD); region=board(bs.decode()); p=u(K+P); series=u(K+'series')
    h=provider(series.decode(),p.decode())
    new=adapt(source.decode(),up.decode()).encode()
    files={'fc/Sm8750Adsp.cpp':new,'fc/board.toml':bs,'host/provider-helpers.inc':h.encode(),
           'LICENSE.downstream':(ROOT/'LICENSE').read_bytes(),'NOTICE.downstream':(ROOT/'NOTICE').read_bytes(),
           'LICENSE.upstream':u('LICENSE'),'NOTICE.upstream':u('NOTICE'),'LICENSE.provider':u(K+P+'.license'),'LICENSES/APSL-2.0.txt':u('LICENSES/APSL-2.0.txt')}
    for n in ('QcomRpmh.h','QcomRpmh.c'):
        rel=AD.rsplit('/',1)[0]+'/'+n
        data=f(rel)
        if data!=u(rel):raise ValueError('FC/system pure helper mismatch: '+n)
        files['fc/'+n]=data
    sources={n:sha(v) for n,v in [('FC historical caller',source),('FC board',bs),('system ordinary consumer',up),('provider patch',p),('provider series',series)]}
    m={'schema':1,'board':'TB322FC','baseline':FCBASE,'upstream':PIN,'inputs_sha256':sources,'fc_adsp_range':region,
       'caller_calls':4,'voter':51,'release':0,'files':{n:sha(v) for n,v in files.items()},
       'scope':'source overlay only','target_link':'BLOCKED','device':'NOT RUN'}
    out.parent.mkdir(parents=True,exist_ok=True)
    with tempfile.TemporaryDirectory(dir=out.parent,prefix='tm110-adsp-') as tmp:
        d=Path(tmp)/'stage'; d.mkdir()
        for n,v in files.items():
            q=d/n;q.parent.mkdir(parents=True,exist_ok=True);q.write_bytes(v)
        (d/'manifest.json').write_text(json.dumps(m,sort_keys=True,indent=2)+'\n');d.rename(out)
    print('PASS staged ordinary FC caller + provider source contract; no target object or device')
    return m
if __name__=='__main__':
    a=argparse.ArgumentParser(description=__doc__)
    for n in ('system','out'):a.add_argument('--'+n,required=True,type=Path)
    args=a.parse_args();stage(args.system,args.out)
