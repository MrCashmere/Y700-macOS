# SPDX-License-Identifier: LicenseRef-MITNC-1.0
"""Build native desktop programs with the upstream board transforms and the macOS SDK."""
from pathlib import Path
import subprocess as sp, sys, shutil
here=Path(__file__).resolve().parent
src=here.parent
root=src.parent
sys.path.insert(0,str(src/'y700_builtin'))
import service

def run(*args):
    sp.run(args,check=True)

def build(out,experimental):
    out.mkdir(parents=True,exist_ok=True)
    menu=src/'y700-macos/userland/menubar'
    app=out/'ErhaiStatus.app'
    if not app.exists():
        run(root/'bin/7zz','x','-o'+str(out),root/'project.img','opt/erhai/Applications/ErhaiStatus.app')
        shutil.move(out/'opt/erhai/Applications/ErhaiStatus.app',app)
    for lang in ('zh-Hans','en'):
        p=Path(lang+'.lproj/Localizable.strings')
        shutil.copyfile(menu/p,app/'Contents/Resources'/p)
        run('plutil','-lint',app/'Contents/Resources'/p)
    run(sys.executable,'-B',menu/'tests/localization_test.py')
    sdk=sp.check_output(['xcrun','--show-sdk-path'],text=True).strip()
    cc=['/usr/bin/clang','-target','arm64-apple-macos14.0','-isysroot',sdk,'-Oz','-fblocks',
        '-Wall','-Wextra','-Werror','-fobjc-arc','-Wl,-dead_strip','-Wl,-x']
    libs=[x for lib in 'AppKit Foundation CoreFoundation CoreGraphics QuartzCore CoreServices ApplicationServices IOKit'.split()
          for x in ['-framework',lib]]
    binary=app/'Contents/MacOS/ErhaiStatus'
    if experimental:
        cc.append('-DY700_MIRROR_TOUCH')
    run(*cc,'-I',menu,*sorted(menu.glob('*.m')),*libs,'-o',binary)
    for marker in (b'panel.orient.title',b'panel.orient.lock',b'panel.torch.title',b'sm8750-torch-set',
                   b'miaoyu114514-coder/Y700-macOS',b'panel.power.netCell'):
        assert marker in binary.read_bytes(),marker
    run(sys.executable,'-B',service.source/'board-header.py',service.repo/'boards/erhai/board.toml',out/'ErhaiSensorsBoard.h')
    text=service.rotation_source()
    if not experimental:
        # The upstream-only image reuses E's original touch object.
        cc.append('-DY700_E_NATIVE')
    if experimental:
        start='static int boardTick(void){'
        assert text.count('#include "builtin.h"')==1
        header=(service.here/'builtin.h').read_text()
        assert header.count(start)==1
        (out/'builtin.h').write_text(header.replace(start,'#include "cover_agent.h"\n'+start+'\n    y700CoverTick();'))
    (out/'rotate.m').write_text('#import <AppKit/AppKit.h>\n'+text)
    includes=[out,here,service.here,service.a,service.s,service.repo/'drivers/common/include',
              src/'Y700Keyboard/LockKeyboard',src/'y700_native']
    rot=out/'sm8750-rotated'
    run(*cc,*[x for p in includes for x in ['-I',p]],out/'rotate.m',service.a/'AutoRotate.c',
        *(service.s/(s+'.c') for s in ('SensorsPolicy','SensorsOrient','SensorsFixed')),*libs,'-o',rot)
    for p,key in [(rot,'org.erhai.sm8750-rotated'),(binary,'org.erhai.status')]:
        run('codesign','-f','-s','-','-i',key,'--timestamp=none',p)
        run('codesign','--verify','--strict',p)
    assert b'Y700 panel conversion' in rot.read_bytes()
    assert b'_CFRunLoopTimerCreateWithHandler' in rot.read_bytes()
    print('PASS signed status and rotation',binary.stat().st_size,rot.stat().st_size)

if __name__=='__main__':
    build(Path(sys.argv[1]).resolve(),'--experimental' in sys.argv)
