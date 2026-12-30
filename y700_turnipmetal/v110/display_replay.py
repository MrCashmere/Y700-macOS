# SPDX-License-Identifier: LicenseRef-MITNC-1.0
"""Compile actual old/new generated FC methods against deterministic host IOMFB mocks."""
import json
import os
from pathlib import Path
import subprocess as sp
import sys

def body(s,name):
    start=s.index(name)
    return s[start:s.index('\n}',start)+2]
def main():
    abi,external,mode,folder,producer = sys.argv[1:]
    s=sys.stdin.read()
    patched=mode=='after'
    methods='\n'.join(body(s,k) for k in ['bool NativeGopDisplay::clean_queue_gated()',
        'void NativeGopDisplay::vblFired(', 'void NativeGopDisplay::vsyncIrqCallback(',
        'IOReturn NativeGopDisplay::notify_swap_done_gated('])
    # Extract actual gate transition and attach fragments; the surrounding modes,
    # hotplug, power and register I/O are outside this harness.
    a=s.index('    if (on == fDisplayOn)')
    power=s[a:s.index('    fDisplayOn = on;',a)+len('    fDisplayOn = on;')]
    attach=''
    if external=='1':
        a=s.rindex('    if (attach) {',0,s.index('        fPlugged = true;'))
        attach=s[a:s.index('        setProperty(',s.index('        fPlugged = true;',a))]+'    }'
    helper=''
    if patched:
        a=s.index('#if NATIVE_GOP_IOMFB_ABI == 2\n    // IRQ writer;')
        helper=s[a:s.index('#endif',a)+6]
    s1=(Path(__file__).with_name('frame_host.cpp').read_text().replace('/*METHODS*/',methods)
        .replace('/*POWER*/',power).replace('/*ATTACH*/',attach).replace('/*EDGE*/',helper))
    prefix=Path(folder)/f'{external}-{abi}-{mode}'
    prefix.with_suffix('.cpp').write_text(s1)
    flags=['-fsanitize=address,undefined','-fno-sanitize-recover=all']
    if sys.platform.startswith('linux'): flags+=['-fno-pie','-no-pie']
    sp.run([os.environ.get('CXX','c++'),'-std=c++17','-O1','-Wall','-Wextra','-Werror',
            *flags,'-DNATIVE_GOP_IOMFB_ABI='+abi,'-DEXTERNAL='+external,'-DPATCHED='+str(int(patched)),
            str(prefix.with_suffix('.cpp')),'-o',str(prefix)],check=True)
    result=json.loads(sp.check_output([prefix],text=True))
    print(json.dumps(dict(**result,abi=int(abi),phase=mode)))
if __name__=='__main__':main()
