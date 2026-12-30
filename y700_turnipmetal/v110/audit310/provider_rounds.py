# SPDX-License-Identifier: LicenseRef-MITNC-1.1
import ctypes as C
import re

def run(ctx):
    S,system,out,stage,HERE,flags,cc,cmd,row,typed,U=[ctx[q] for q in ('S','system','out','stage','HERE','flags','cc','cmd','row','typed','U')]
    lines=S.read(system,S.K+'local/arm64-hold-the-SoCCP-s-bus-path-asleep-until-it-parks-in-D3.patch',S.PIN).decode().splitlines()
    src='\n'.join(s[1:] for s in lines if s.startswith('+') and not s.startswith('+++'))
    sig='sm8750_rpmh_proxy_arc(uint32_t addr, uint32_t level)'
    fn='kern_return_t\n'+sig+src.split('kern_return_t\n'+sig,1)[1].split('\n}',1)[0]+'\n}'
    patch=S.read(system,S.K+S.P,S.PIN).decode()
    hunks=re.split(r'^@@[^\n]*\n',patch,flags=re.M)
    # Only replace the public function signature and its transaction-body hunk, not other kernel code.
    fn=S.once(fn,sig,'sm8750_rpmh_proxy_arc(uint32_t voter, uint32_t addr, uint32_t level)')
    selected=[s.splitlines() for s in hunks if s.startswith(' \tif (!sm8750_rpmh_lock_acquire(&istate))') and '+\tkern_return_t kr = KERN_RESOURCE_SHORTAGE;' in s]
    if len(selected)!=1:raise ValueError('ambiguous public provider body')
    old,new=('\n'.join(x[1:] for x in selected[0] if x.startswith((' ',sign))) for sign in ('-','+'))
    fn=S.once(fn,old,new)
    (out/'provider-function.inc').write_text(fn+'\n')
    cmd([cc,'-std=c11',*flags,'-x','c','-shared','-I',out,'-I',stage/'host',HERE/'provider.inc','-o',out/'provider.so'])
    lib=C.CDLL(str(out/'provider.so'))
    for n,rt,argv in [('reset_provider',None,()),('env_provider',None,(U,U,U)),('add_own',None,(U,U)),('counters',U,(U,)),('occupied',U,()),('raised',U,(U,U)),('sm8750_rpmh_proxy_arc',C.c_int,(U,U,U))]:typed(lib,n,rt,*argv)
    reset,env,own,obs,count,raised,vote=[getattr(lib,k) for k in ['reset_provider','env_provider','add_own','counters','occupied','raised','sm8750_rpmh_proxy_arc']]
    A,B=0x32110,0x45324
    def r(t,a,b):row(t,'actual ordinary provider body + three pinned helper bodies; host lock/transport/own-cache fixtures',a,b)
    reset();env(0,1,0);r('Missing DRV ends before lock or transport',(vote(51,A,3),obs(1),obs(5)),(5,0,0))
    reset();env(1,0,0);r('Contended lock returns timeout without sending or unlocking',(vote(51,A,3),obs(1),obs(2),obs(5)),(49,1,0,0))
    reset();r('First vote sends exactly one acknowledged command',(vote(51,A,3),obs(5),obs(6),obs(7),obs(8)),(0,1,A,3,1))
    reset();own(A,7);r('Higher existing awake vote dominates the new proxy',(vote(51,A,3),obs(7)),(0,7))
    reset();own(A,0xffffffff);r('Unset awake marker contributes zero, not UINT_MAX',(vote(51,A,4),obs(7)),(0,4))
    reset();vote(51,A,3);vote(72,A,7);r('Different consumers coexist on one rail',(count(),raised(A,0)),(2,7))
    reset();vote(51,A,8);vote(51,B,3);r('One consumer owns independent entries on two rails',(count(),raised(A,0),raised(B,0)),(2,8,3))
    reset();vote(51,A,8);vote(51,A,2);r('Replacement of a nonzero vote uses its original slot',(count(),raised(A,0),obs(7)),(1,2,2))
    reset();vote(51,A,9);vote(72,A,5);vote(51,A,0);r('Removing only the dominant proxy exposes the other vote',(count(),obs(7)),(1,5))
    reset();own(A,4);vote(51,A,7);vote(51,A,0);r('Removing the final proxy restores the independent own vote',(count(),obs(7)),(0,4))
    reset();vote(51,A,5);r('Later lower HLOS write cannot undercut a held proxy',raised(A,2),5)
    r('Later higher HLOS write passes through unchanged',raised(A,8),8)
    r('A vote on another rail never raises an unrelated awake word',raised(B,1),1)
    reset();[vote(i+1,A,i+1) for i in range(8)];r('Ninth distinct voter fails closed without issuing ninth transfer',(vote(99,A,5),count(),obs(5),obs(2)),(3,8,8,9))
    r('An existing owner still updates when all slots occupied',(vote(4,A,15),count(),obs(7)),(0,8,15))
    vote(2,A,0);r('A released slot is reused by an unrelated rail',(vote(90,B,9),count(),raised(B,0)),(0,8,9))
    reset();env(1,1,1);r('Failed initial transport rolls back slot occupancy',(vote(51,A,4),count(),obs(3),obs(4),obs(2)),(5,0,1,0,1))
    reset();vote(51,A,7);env(1,1,1);r('Failed replacement restores old level',(vote(51,A,2),raised(A,0),obs(3),obs(4)),(5,7,1,1))
    reset();vote(51,A,7);env(1,1,1);r('Failed withdrawal retains the provider vote',(vote(51,A,0),raised(A,0),count()),(5,7,1))
    env(1,1,0);r('An explicit retry after transport recovery frees the retained vote',(vote(51,A,0),count(),obs(7),obs(2)),(0,0,0,3))
