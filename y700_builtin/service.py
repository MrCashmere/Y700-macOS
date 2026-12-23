#!/usr/bin/env python3
# SPDX-License-Identifier: BSD-2-Clause-Patent
"""Build the existing rotation service with the TB322FU desktop policy."""
import hashlib,os,re,subprocess as sp,sys
from pathlib import Path
here=Path(__file__).resolve().parent
root=here.parent
repo=root/'y700-macos'
base=Path('/root/y700-build')
stage=Path(os.environ.get('Y700_STAGE','/root/y700-port'))/'apps'
source=repo/'drivers/soc/sensors'
a=source/'Sm8750Rotate'
s=source/'Sm8750Sensors'
original=base/'rotate/install/usr/local/libexec/sm8750-rotated'
def run(*args):sp.run(args,check=True)
def read(*args):return sp.check_output(args,text=True)
def rotation_source():
    path=a/'daemon/sm8750-rotated.m'
    assert hashlib.sha256(path.read_bytes()).hexdigest()=='880ddc69bba68dd8ef19488dc23f7a53fcdef85d03d6c2fb86d4cb98cd611060'
    code=path.read_text()
    assert code.count('if (!gLevel) {')==code.count('int main(int argc')==1
    text=code.replace('int main(int argc','#include "builtin.h"\nint main(int argc').replace(
        'if (!gLevel) {','if(argc==1 && !gLevel)return boardLoop();\n        if (!gLevel) {')
    assert text.count('if (doProbe) {')==1 and text.count('CFRunLoopRun();')==1 and text.count('par_defaults(c);')==1
    text=text.replace('par_defaults(c);','par_defaults(c);\n    c->rot.degrees[0]=270; c->rot.degrees[1]=0; c->rot.degrees[2]=90; c->rot.degrees[3]=180;')
    text=text.replace('if (doProbe) {','if (doProbe) {\n            printf("Y700 panel running=%d\\n",nativePanelRunning());')
    text=text.replace('CFRunLoopRun();','boardStartTimer();\n        CFRunLoopRun();')
    return text
def build():
    stage.mkdir(exist_ok=True,parents=True)
    sdk=Path(os.environ['Y700_DARWIN_HEADERS'])
    assert (sdk/'usr/include/crt_externs.h').exists()
    run(sys.executable,source/'board-header.py',repo/'boards/erhai/board.toml',stage/'ErhaiSensorsBoard.h')
    (stage/'rotate.m').write_text(rotation_source())
    objs=[]
    for src in [stage/'rotate.m',a/'AutoRotate.c',s/'SensorsPolicy.c',s/'SensorsOrient.c',s/'SensorsFixed.c']:
        obj=stage/(src.stem+'.o')
        objs.append(obj)
        flags=['-fobjc-arc','-include',here/'platform.h'] if src.suffix=='.m' else []
        run('clang','-target','arm64-apple-macos14','-isysroot',sdk,'-Wno-incompatible-sysroot',
            '-Wall','-Wextra','-Werror','-fblocks','-Oz','-I',stage,'-I',here,'-I',a,'-I',s,
            '-I',repo/'drivers/common/include','-I',root/'Y700Keyboard/LockKeyboard','-I',root/'y700_native',
            *flags,'-c',src,'-o',obj)
    # Import only the macOS symbols of the original service and the desktop
    # geometry APIs. No iOS libraries, accessibility grants or new launch jobs.
    libs={'libSystem':['dyld_stub_binder','__NSGetEnviron','_access','_bzero','_getenv','_getuid','_posix_spawn','_sscanf','_waitpid','_memset','_memcpy'],
          'libobjc':['_objc_autoreleaseReturnValue'], 'IOKit':['_IOServiceGetMatchingService'], 'Foundation':[],
          'AppKit':['_OBJC_CLASS_$_NSRunningApplication'],
          'CoreFoundation':['_CFPreferencesCopyAppValue','_kCFBooleanTrue'],
          'CoreGraphics':['_CGDisplayIsActive','_CGDisplayIsInMirrorSet','_CGDisplayMirrorsDisplay']}
    for sym,lib in re.findall(r'external (\S+) \(from (\w+)\)',read('llvm-nm','-um',original)):
        libs[lib].append(sym)
    stubs=[]
    for name,syms in libs.items():
        ver='C' if name in ('AppKit','Foundation') else 'A'
        path=f'/System/Library/Frameworks/{name}.framework/Versions/{ver}/{name}'
        if name=='libSystem':path='/usr/lib/libSystem.B.dylib'
        if name=='libobjc':path='/usr/lib/libobjc.A.dylib'
        stub=stage/(name+'.tbd')
        stub.write_text(f"""--- !tapi-tbd
tbd-version: 4
targets: [ arm64-macos ]
install-name: '{path}'
exports:
  - targets: [ arm64-macos ]
    symbols: {sorted(set(syms))}
...
""")
        stubs.append(stub)
    out=stage/'sm8750-rotated'
    run('ld64.lld-18','-arch','arm64','-platform_version','macos','14.0','26.1',
        '-adhoc_codesign','-dead_strip','-x','-o',out,*objs,*stubs)
    imports=read('llvm-nm','-u',out)
    assert not any(x in imports for x in ('CGEvent','PostEventAccess','_AXUI','IOHIDDevice','IOHIDManager'))
    assert '_IORegistryEntrySetCFProperty' in imports and '_CFPreferencesCopyAppValue' in imports
    print('PASS stock rotation service with board policy, no event posting or input monitoring',out.stat().st_size)
if __name__=='__main__':build()
