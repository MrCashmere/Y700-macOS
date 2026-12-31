# SPDX-License-Identifier: LicenseRef-MITNC-1.1
import json,os,struct,subprocess as sp
from pathlib import Path
HERE=Path(__file__).resolve().parent
def fdt(children):
    keys=bytearray();table={};tokens=bytearray()
    def cell(*x): return struct.pack('>'+'I'*len(x),*x)
    def pad(b):return b+bytes((-len(b))%4)
    def emit(node):
        name,props,children=node;tokens.extend(cell(1)+pad(name.encode()+b'\0'))
        for key,data in props:
            if key not in table:table[key]=len(keys);keys.extend(key.encode()+b'\0')
            tokens.extend(cell(3,len(data),table[key])+pad(data))
        for n in children:emit(n)
        tokens.extend(cell(2))
    emit(('',[],children));tokens.extend(cell(9));offset=56+len(tokens)
    return cell(0xd00dfeed,offset+len(keys),56,offset,40,17,16,0,len(keys),len(tokens))+bytes(16)+tokens+keys
def node(name,props,children=()):
    b=struct.pack('<II',len(props),len(children))
    for k,v in props:
        b+=struct.pack('<32sI',k.encode(),len(v))+v+bytes((-len(v))%4)
    return b+b''.join(children)
def adtvals(blob):
    def read(at):
        np,nc=struct.unpack_from('<II',blob,at);at+=8;props={}
        for _ in range(np):
            n,l=struct.unpack_from('<32sI',blob,at);at+=36
            props[n.rstrip(b'\0').decode()]=blob[at:at+l];at+=(l+3)&~3
        children=[]
        for _ in range(nc):v,at=read(at);children.append(v)
        return (props,children),at
    tree,end=read(0)
    if end!=len(blob):raise ValueError('extra ADT bytes')
    return tree
def run(ref,boot,out):
    drv=ref/'drivers/soc/virt';build=out/'host';build.mkdir()
    local=os.getenv('FC_VIRT_LOCAL_NO_LSAN')=='1'
    if local and os.getenv('GITHUB_ACTIONS')=='true':raise ValueError('hosted CI requires LSan')
    env={**os.environ,'ASAN_OPTIONS':'detect_leaks='+('0' if local else '1')+':halt_on_error=1','UBSAN_OPTIONS':'halt_on_error=1'}
    def go(cmd):
        return sp.run([str(x) for x in cmd],cwd=build,env=env,check=True,text=True,stdout=sp.PIPE).stdout
    flags=['-g','-O1','-Wall','-Wextra','-Werror','-fno-omit-frame-pointer','-fno-pie','-fsanitize=address,undefined','-fno-sanitize-recover=all']
    link=['-no-pie'];cc=os.getenv('CC','cc');cxx=os.getenv('CXX','c++')
    go([cc,'-std=c11',*flags,'-DDARWIN_IDENTITY_HOST_TEST','-I',boot,'-c',boot/'DarwinBundle.c','-o','bundle.o'])
    go([cc,'-std=c11',*flags,'-I',boot,'-c',boot/'FcRmReader.c','-o','reader.o'])
    go([cxx,'-std=c++17',*flags,*link,'-pthread','-I',drv,HERE/'host.cpp','bundle.o','reader.o','-o','contract'])
    go([cxx,'-std=c++17',*flags,*link,'-I',drv,drv/'tests/abi_host.cpp','-o','upstream-abi'])
    go(['./upstream-abi']); cases=['upstream-abi-main']; cases += [s.removeprefix('PASS ') for s in go(['./contract']).splitlines() if s.startswith('PASS ')]
    caps=struct.pack('>QQ',0x888,0x999); irq=struct.pack('>IIIIII',0,601,1,0,602,1)
    good=[('reg',caps),('interrupts',irq),('compatible',b'example,first\0gunyah-resource-manager\0')]
    def rm(props):return ('rm@0',props,[])
    def hv(*kids,props=()):return ('hypervisor',props,list(kids))
    def alter(key,v):return [(k,(v if k==key else x)) for k,x in good]
    matrix=[
       ('valid-fc-synthetic',[hv(rm(good))],True),
       ('explicit-okay-child',[hv(rm(good+[('status',b'okay\0')]))],True),
       ('disabled-child',[hv(rm(good+[('status',b'disabled\0')]))],False),
       ('disabled-parent',[hv(rm(good),props=[('status',b'disabled\0')])],False),
       ('duplicate-active-node',[hv(rm(good),rm(good))],False),
       ('inactive-sibling',[hv(rm(good+[('status',b'disabled\0')]),rm(good))],True),
       ('absent-rm',[hv()],False),('wrong-path',[('soc',[],[rm(good)])],False),
       ('missing-irq',[hv(rm([i for i in good if i[0]!='interrupts']))],False),
       ('wrong-compatible',[hv(rm(alter('compatible',b'other\0')))],False),
       ('same-queue',[hv(rm(alter('reg',struct.pack('>QQ',7,7))))],False),
       ('same-spi',[hv(rm(alter('interrupts',struct.pack('>IIIIII',0,600,1,0,600,1))))],False),
       ('unsupported-trigger',[hv(rm(alter('interrupts',struct.pack('>IIIIII',0,601,4,0,602,4))))],False),
       ('opaque-capability-be64',[hv(rm(alter('reg',struct.pack('>QQ',1<<40,1<<48))))],True)]
    for tag,children,valid in matrix:
        (build/'in.dtb').write_bytes(fdt(children)); stale=bytes.fromhex('ab'*40)
        chosen=node('chosen',[('name',b'chosen\0'),('retain-me',b'FC'),('fc-gunyah-rm-v1',stale)])
        t=node('',[('name',b'root\0')],[chosen]);(build/'in.adt').write_bytes(t)
        go(['./contract','handoff','in.dtb','in.adt','out.adt','0'])
        _,childrenOut=adtvals((build/'out.adt').read_bytes())
        props=childrenOut[0][0]; val=props['fc-gunyah-rm-v1']
        if props['retain-me']!=b'FC': raise ValueError('lost FC property')
        if valid:
            c=(struct.pack('>QQ',1<<40,1<<48) if tag.startswith('opaque-') else caps)
            if val!=c+irq:raise ValueError(tag+' wrong ADT')
            (build/'cap.bin').write_bytes(val)
            if go(['./contract','decode','cap.bin']).strip()!='%d %d 633 634'%struct.unpack('>QQ',c):raise ValueError(tag+' decode')
        elif val!=bytes(40): raise ValueError(tag+' stale descriptor')
        cases.append(tag)
    (build/'in.dtb').write_bytes(fdt([hv(rm(good))]))
    new=node('',[('name',b'root\0')],[node('chosen',[('name',b'chosen\0')])]); (build/'in.adt').write_bytes(new)
    go(['./contract','handoff','in.dtb','in.adt','out.adt','76'])
    if adtvals((build/'out.adt').read_bytes())[1][0][0].get('fc-gunyah-rm-v1')!=caps+irq: raise ValueError('not inserted')
    cases.append('insert-at-exact-capacity')
    r=sp.run(['./contract','handoff','in.dtb','in.adt','out.adt','75'],cwd=build,env=env)
    if r.returncode!=2:raise ValueError('missing ADT capacity guard')
    cases.append('reject-short-adt-room')
    if len(cases)!=len(set(cases)) or len(cases)!=35:raise ValueError('unexpected host inventory '+repr(cases))
    return {'cases':cases,'asan':True,'ubsan':True,'lsan':not local,'driver_target_built':False,'true_guest_io_or_dma':'NOT RUN'}
