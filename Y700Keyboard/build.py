#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""Build Y700 Keyboard in WSL using clang and ld64.lld. No Apple binaries are bundled."""
import hashlib
import plistlib
import subprocess as sp
from pathlib import Path
from tempfile import TemporaryDirectory
from zipfile import ZipFile,ZIP_DEFLATED

here=Path(__file__).resolve().parent
with TemporaryDirectory() as tmp:
    root=Path(tmp)
    app=root/'Y700 Keyboard.app'
    contents=app/'Contents'
    exe=contents/'MacOS/Y700Keyboard'
    exe.parent.mkdir(parents=True)
    obj=root/'Keyboard.o'
    sp.run(['clang','-target','arm64-apple-macos13','-O2','-Wall','-Wextra','-Werror',
            '-Wno-unused-parameter','-fno-objc-arc','-c',here/'Keyboard.m','-o',obj],check=True)
    # Only the imported ABI is needed by the cross-linker. The system loader resolves it.
    libs={
        '/usr/lib/libSystem.B.dylib':['_dlopen','_dlsym','_getuid','___stack_chk_fail','___stack_chk_guard','dyld_stub_binder','__Unwind_Resume'],
        '/usr/lib/libobjc.A.dylib':['__objc_empty_cache','_objc_alloc','_objc_autoreleasePoolPop','_objc_autoreleasePoolPush','_objc_msgSend','_objc_retain','_objc_release','___objc_personality_v0','_objc_terminate','_objc_begin_catch','_objc_end_catch','_objc_exception_rethrow','_objc_exception_throw'],
        '/System/Library/Frameworks/AppKit.framework/Versions/C/AppKit':['_NSFontAttributeName','_NSForegroundColorAttributeName'],
        '/System/Library/Frameworks/Foundation.framework/Versions/C/Foundation':[],
        '/System/Library/Frameworks/CoreGraphics.framework/Versions/A/CoreGraphics':['_CGEventCreateKeyboardEvent','_CGEventPost','_CGEventSetFlags','_CGPreflightPostEventAccess','_CGRequestPostEventAccess'],
        '/System/Library/Frameworks/CoreFoundation.framework/Versions/A/CoreFoundation':['_CFRelease','_CFArrayGetCount','_CFArrayGetValueAtIndex','___CFConstantStringClassReference'],
        '/System/Library/Frameworks/Carbon.framework/Versions/A/Frameworks/HIToolbox.framework/Versions/A/HIToolbox':['_TISCopyCurrentKeyboardInputSource','_TISCreateInputSourceList','_TISGetInputSourceProperty','_TISSelectInputSource','_kTISPropertyInputSourceID'],
    }
    stubs=[]
    for i,(name,syms) in enumerate(libs.items()):
        for s in sp.check_output(['llvm-nm','-u',obj],text=True).splitlines():
            if s.startswith('_OBJC_'):
                foundation=s.split('$_')[-1] in ('NSPipe','NSTask','NSTimer','NSURL','NSDictionary','NSString','NSObject','NSArray','NSFileHandle','NSThread','NSBundle')
                if i==(3 if foundation else 2):syms.append(s)
        f=root/f'lib{i}.tbd'
        f.write_text(f"""--- !tapi-tbd
tbd-version: 4
targets: [ arm64-macos ]
install-name: '{name}'
exports:
  - targets: [ arm64-macos ]
    symbols: {syms}
...
""")
        stubs.append(f)
    ident='local.y700.LandscapeKeyboard'
    sp.run(['ld64.lld-18','-arch','arm64','-platform_version','macos','13.0','15.0','-adhoc_codesign',
            '-o',exe,obj,*stubs],check=True)
    (contents/'Info.plist').write_bytes(plistlib.dumps(dict(CFBundleIdentifier=ident,CFBundleExecutable=exe.name,
        CFBundleName='Y700 Keyboard',CFBundleDisplayName='Y700 Keyboard',CFBundleVersion='6',CFBundleShortVersionString='1.3.1',
        CFBundlePackageType='APPL',LSMinimumSystemVersion='13.0',LSUIElement=True,NSHighResolutionCapable=True,
        NSAccessibilityUsageDescription='Only sends keys you press on the floating keyboard to the active app.')))
    dest=here/'Y700-Keyboard.zip'
    with ZipFile(dest,'w',ZIP_DEFLATED) as z:
        for f in sorted(contents.rglob('*')):
            if f.is_file():z.write(f,f.relative_to(root))
    print(dest.stat().st_size,hashlib.sha256(dest.read_bytes()).hexdigest())
    sp.run(['llvm-objdump','--macho','--dylibs-used',exe],check=True)
