#!/usr/bin/env python3
# SPDX-License-Identifier: BSD-2-Clause-Patent
from pathlib import Path
import hashlib,os,sys,subprocess as sp
here=Path(__file__).resolve().parent
root=here.parent
sys.path.insert(0,str(root/'y700_builtin'))
import service
stage=service.stage
menu=root/'y700-macos/userland/menubar'
orig=service.base/'utilities/install/Applications/ErhaiStatus.app'
app=stage/'menu/install/Applications/ErhaiStatus.app'
binary=Path('Contents/MacOS/ErhaiStatus')

def run(*args):sp.run(args,check=True)
def digest(p):return hashlib.sha256(p.read_bytes()).hexdigest()
def build():
    stage.mkdir(exist_ok=True)
    service.build()
    run('g++','-std=c++17','-O1','-Wall','-Wextra','-Werror','-fsanitize=address,undefined',
        '-no-pie','-I',root/'y700_native','-I',service.here,service.here/'test.cpp','-o',stage/'locktest')
    run(stage/'locktest')
    for test in ['charge','format','version']:
        out=stage/(test+'-test')
        run('cc','-std=c11','-Wall','-Wextra','-Werror','-fsanitize=address,undefined','-no-pie',
            '-I',menu,menu/'tests'/(test+'_test.c'),'-lm','-o',out)
        run(out,*([here/'charge.txt',here/'second.txt',here/'meter.txt',here/'final-meter.txt'] if test=='charge' else []))
    run(sys.executable,'-B',menu/'tests/localization_test.py')
    sdk=Path(os.environ['STATUS_SDK'])
    assert (sdk/'System/Library/Frameworks/AppKit.framework/Headers/AppKit.h').is_file()
    assert digest(orig/binary)=='c5d6883e3a08203c306648d2d5fb536ec8668cd1ac131b4b06cb9ea74e4d6032'
    # Reuse the installed bundle metadata and resources. Link the six original
    # compilation units with ld64.lld's ad hoc signer, as for sm8750-rotated.
    import shutil
    shutil.copytree(orig,app,dirs_exist_ok=True)
    for lang in ('en','zh-Hans'):
        rel=Path(lang+'.lproj/Localizable.strings')
        shutil.copyfile(menu/rel,app/'Contents/Resources'/rel)
    objects=[]
    for name in ('SystemMetrics','BootSwitch','UpdateChecker','MenuBarRenderer','StatusPopoverView','main'):
        obj=stage/(name+'.o')
        run('clang','-target','arm64-apple-macos14.0','-isysroot',sdk,'-Wall','-Wextra','-Werror',
            '-Oz','-fobjc-arc','-fblocks','-I',menu,'-c',menu/(name+'.m'),'-o',obj)
        objects.append(obj)
    libs='AppKit Foundation CoreFoundation CoreGraphics QuartzCore CoreServices ApplicationServices IOKit'
    run('ld64.lld-18','-arch','arm64','-platform_version','macos','14.0','26.5','-syslibroot',sdk,
        '-adhoc_codesign','-dead_strip','-x','-o',app/binary,*objects,
        *[x for lib in libs.split() for x in ('-framework',lib)],'-lobjc','-lSystem')
    data=(app/binary).read_bytes()
    assert b'Y700\0' in data and b'OnePlus Pad 2 Pro' not in data
    for p in (app/binary,stage/'sm8750-rotated'):
        print(p.name,p.stat().st_size,digest(p))
if __name__=='__main__':build()
