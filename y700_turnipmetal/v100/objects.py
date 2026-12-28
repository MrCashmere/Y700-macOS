# SPDX-License-Identifier: LicenseRef-MITNC-1.0
"""Build public ARM64e GPU primitives for the candidate: real target code, not a kext or kernel collection."""
import hashlib
import json
import os
import struct
import subprocess as sp

def sha(p):
    with p.open('rb') as f:return hashlib.file_digest(f,'sha256').hexdigest()


def build(s,t,out,manifest):
    gpu=s/'drivers/soc/gpu/Sm8750Gpu'
    pm4=gpu/'kits/AdrenoPM4';rpmh=gpu/'adreno830/platform/sm8750'
    sources=[*sorted((t/'kernel/ArmSmmu4K').glob('*.c')),pm4/'AdrenoPM4.c',*sorted(rpmh.glob('*.c'))]
    names={p.stem for p in sources}
    if names!={'ArmSmmu4KContext','ArmSmmu4KPaged','ArmSmmu4KProgram','AdrenoPM4','Sm8750Rpmh','Sm8750GpuPower','Sm8750AossQmp','Sm8750SocInfo','Sm8750Tsens'}:raise ValueError('target set changed')
    out.mkdir(parents=True,exist_ok=False)
    clang=os.environ.get('CLANG','clang'); ar=os.environ.get('LLVM_AR','llvm-ar'); nm=os.environ.get('LLVM_NM','llvm-nm')
    flags=['-target','arm64e-apple-macos26.0','-std=c11','-ffreestanding','-fno-builtin','-fno-common',
           '-mkernel','-ffixed-x18','-mno-red-zone','-mgeneral-regs-only','-O2','-Wall','-Wextra','-Werror']
    objects=[]
    for source in sources:
        obj=out/(source.stem+'.o')
        sp.run([clang,*flags,'-I',rpmh,'-I',s/'drivers/common/rpmh','-I',s/'drivers/common/include','-c',source,'-o',obj],check=True)
        magic,cpu,sub,kind=struct.unpack_from('<4I',obj.read_bytes())
        if (magic,cpu,sub&0xffffff,kind)!=(0xfeedfacf,0x0100000c,2,1):raise ValueError('not arm64e MH_OBJECT')
        objects.append(obj)
    library=out/'libY700TM100Public.a'
    sp.run([ar,'rcsD',library,*objects],check=True)
    members=sp.check_output([ar,'t',library],text=True).splitlines()
    if members!=[p.name for p in objects]:raise ValueError('archive members differ')
    symbols=sp.check_output([nm,'--defined-only','--extern-only',library],text=True)
    if not all(name in symbols for name in ['_AdrenoPM4Type7','_Sm8750CmdDbCopy','_ArmSmmu4K']): raise ValueError('public target symbols missing')
    (out/'objects.json').write_text(json.dumps({
       'status':'target primitives only; not an Apple driver, kext, image, or device result','source_pins':manifest['inputs'],
       'compiler':sp.check_output([clang,'--version'],text=True).splitlines()[0],'flags':flags,
       'files':{p.name:{'bytes':p.stat().st_size,'sha256':sha(p)} for p in [*objects,library]}},indent=2)+'\n')
    print('PASS 9 real target arm64e objects, deterministic archive',sha(library),library.stat().st_size,flush=True)
