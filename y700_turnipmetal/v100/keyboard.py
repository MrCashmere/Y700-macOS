# SPDX-License-Identifier: LicenseRef-MITNC-1.0
"""Stage the FC K1 keyboard only. No K2/IME injection, AX reads or permission changes."""
import os
import shutil
import struct
import subprocess as sp


def edit(text,old,new):
    if text.count(old)!=1: raise ValueError('changed keyboard source')
    return text.replace(old,new)


def stage(root,here,folder):
    folder.mkdir()
    for f in ['Keyboard.m','keys.h','AppKitMinimal.h','LICENSE']:
        shutil.copyfile(root/'Y700Keyboard'/f,folder/f)
    shutil.copyfile(here/'K1Handoff.h',folder/'K1Handoff.h')
    p=folder/'Keyboard.m';s=p.read_text()
    s=edit(s,'#include "keys.h"','#include "keys.h"\n#include "K1Handoff.h"')
    s=edit(s,'static BOOL pinyinReady;', 'static BOOL pinyinReady;\nstatic K1Queue k1Queue;')
    s=edit(s,'    nWaiting=0;', '    nWaiting=0; k1End(&k1Queue);')
    s=edit(s,'@interface InputHandoff:NSObject','@interface InputHandoff:NSObject { @public K1Epoch token; }')
    pred='k1MayRestore(allowed,watch!=nil,[panel isVisible],!hidden && !nativeMode,recipient && ![recipient isTerminated])'
    for method in ['restore','finish']:
        first='- (void)'+method+':(id)sender{'
        s=edit(s,first,first+'\n    if (!k1Current(&k1Queue,token)) return;\n    if (!'+pred+') { endHandoff(NO); return; }')
    s=edit(s,'        recipient=[previous retain];','        K1Epoch tok=k1Begin(&k1Queue); if (!tok) return;\n        recipient=[previous retain];')
    s=edit(s,'InputHandoff *handoff=[InputHandoff new];','InputHandoff *handoff=[InputHandoff new]; handoff->token=tok;')
    p.write_text(s);return p


def exercise(here,folder,out,cc):
    sp.run([cc,'-std=c11','-Wall','-Wextra','-Werror',here/'k1-policy.c','-o',out/'k1-test'],check=True)
    sp.run([out/'k1-test'],check=True)
    target=out/'Keyboard.o'
    clang=os.environ.get('CLANG','clang')
    # Exactly the project target's compile, not a native macOS GUI test.
    sp.run([clang,'-target','arm64-apple-macos13','-O2','-Wall','-Wextra','-Werror','-Wno-unused-parameter',
            '-fno-objc-arc','-c',folder/'Keyboard.m','-o',target],check=True)
    magic,cpu,_,kind=struct.unpack_from('<4I',target.read_bytes())
    if (magic,cpu,kind)!=(0xfeedfacf,0x0100000c,1): raise ValueError('not an arm64 Mach-O object')
    print('PASS K1 full Objective-C TU -> arm64 Mach-O object; AppKit/focus/device NOT executed',flush=True)
