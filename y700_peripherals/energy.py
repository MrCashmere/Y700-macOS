# SPDX-License-Identifier: LicenseRef-MITNC-1.0
"""Stage the board GPU and persistent UFS policies after the E comparison."""
from pathlib import Path
import collections
import json
import re
import subprocess as sp
import sys
import tempfile

src=Path(__file__).resolve().parents[1]
drivers=src/'y700-macos/drivers'
gpu=drivers/'soc/gpu/Sm8750Gpu'
adreno=gpu/'adreno830'
ufs=drivers/'soc/ufs'

def out(*args):
    return sp.check_output(args,text=True)

def abi(path):
    exports=set(out('llvm-nm','--defined-only','-g','-j',path).split())
    auth=collections.Counter(row.split()[-1] for row in out('otool','-rv',path).splitlines()
                             if ' AUTH ' in row)
    return exports,auth

def apply(work,k):
    work=work.resolve()
    assert k.resolve()==work/'native-kexts' and work!=(src.parent/'work').resolve()
    mod=k/'Sm8750Gpu'
    disk=work/'persistent-kexts/NativeUfs/NativeUfs.o'
    headers=Path(out('xcrun','--show-sdk-path').strip())/'System/Library/Frameworks/Kernel.framework/Headers'
    with tempfile.TemporaryDirectory(dir=work,prefix='energy-') as temp:
        t=Path(temp)
        # The public SDK omits XNU's clear_wait prototype. Keep the original
        # function and types from osfmk/kern/sched_prim.h.
        compat=t/'KernelWait.h'
        compat.write_text('#include <kern/sched_prim.h>\nextern "C" kern_return_t clear_wait(thread_t, wait_result_t);\n')
        args=['/usr/bin/clang++','-target','arm64e-apple-macosx26.0','-std=c++17',
              '-mkernel','-fapple-kext','-fno-c++-static-destructors','-O2','-ffreestanding',
              '-ffixed-x18','-mno-red-zone','-fno-jump-tables','-mgeneral-regs-only',
              '-fno-exceptions','-fno-rtti','-fno-builtin','-fno-stack-protector',
              '-DKERNEL','-DKERNEL_PRIVATE','-DKERNEL_EXTENSION','-DAPPLE',
              '-D__APPLE_API_PRIVATE','-D__APPLE_API_UNSTABLE','-Wno-sign-conversion',
              '-isystem',headers,'-include',src/'y700_dp/KernelTarget.h','-include',compat]
        for d in [ufs,gpu.parent,adreno,adreno/'platform/sm8750',gpu/'board',drivers/'soc/frametrace',
                  *sorted((gpu/'kits').glob('*/')),*sorted((drivers/'common').glob('*/'))]:
            args+=['-I',d]
        body=(ufs/'NativeUfs.cpp').read_text()
        unused='#include <libkern/crypto/sha2.h>'
        assert body.count(unused)==1 and body.lower().count('sha2')==1
        (t/'NativeUfs.cpp').write_text(body.replace(unused,''))
        for obj,unit,flags in (
            (disk,t/'NativeUfs.cpp',['-DNATIVE_UFS_DATA_WRITES=1','-DSM8750_KEXT_NAME="NativeUfs"']),
            *((mod/(stem+'.o'),adreno/(stem+'.cpp'),['-DADRENO830_MACOS','-DSM8750_KEXT_NAME="Gpu"'])
               for stem in ('A830PowerState','Adreno830Start'))):
            assert obj.resolve()==obj and obj.is_file()
            new=t/obj.name
            sp.run([*args,*flags,'-c',unit,'-o',new],check=True)
            exports,auth=abi(obj)
            new_exports,new_auth=abi(new)
            assert exports==new_exports,(obj.name,exports^new_exports)
            assert auth==new_auth,(obj.name,auth-new_auth,new_auth-auth)
            dis=out('llvm-objdump','-d',new)
            assert not re.search(r'\s(?:blr|br)\s+x\d+',dis)
            assert 'arm64e' in out('file',new)
            print('PASS F1.1',obj.name,len(exports),'exports,',sum(auth.values()),'authenticated targets')
            new.replace(obj)
        # The KC loader consumes the coalesced object list. Re-evaluate weak
        # definitions against the new objects and preserve its virtual paths.
        names=json.loads((mod/'objects.json').read_text())
        prefix='/build/native-kexts/Sm8750Gpu/'
        assert all(s==prefix+Path(s).name for s in names)
        objects=[str(mod/Path(s).name) for s in names]
        (t/'objects.json').write_text(json.dumps(objects))
        coal=t/'coalesced'
        sp.run([sys.executable,'-B',src/'y700-macos/tools/build-support/coalesce-weak.py',
                t/'objects.json',coal],check=True)
        target=mod/'coalesced'
        assert json.loads((target/'objects.json').read_text())==[
            prefix+'coalesced/'+Path(s).name for s in names]
        for path in coal.glob('*.o'):
            dest=target/path.name
            if path.stem in ('A830PowerState','Adreno830Start'):
                assert abi(dest)==abi(path),path.name
                path.replace(dest)
            else:
                assert dest.read_bytes()==path.read_bytes(),path.name
