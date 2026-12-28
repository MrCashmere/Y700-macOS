# SPDX-License-Identifier: LicenseRef-MITNC-1.0
"""FC-specific live timing restoration. Patch only the independent TM100 source stage."""
from pathlib import Path
import os
import subprocess as sp
import strictlog

HERE = Path(__file__).resolve().parent
ROOT = HERE.parents[1]

def once(s, old, new):
    if s.count(old) != 1: raise ValueError('unexpected FC source: ' + old[:60])
    return s.replace(old, new)

def prepare(dp):
    folder = dp/'drivers/soc/dp'
    service = folder/'Sm8750Dp.cpp'
    service.write_text(once(service.read_text(), '#include "DpDrain.inc"', '#include "FcModeDrain.inc"'))
    body = (HERE.parent/'DpDrain.inc').read_text()
    body = once(body,'    Candidate step=Candidate::requested;', '''    // A timing belongs to an attached monitor, never to a later cable or wake.
    const bool sameSink=enable && !state.reset && state.cable==servedCable && y700dp::route(state.port);
    Candidate step=Candidate::requested;''')
    body = once(body,'first && previous.id && dock.shared && choice==y700dp::entry(qhd8::target,choice.id)',
                '''first && sameSink && previous.id && !(previous==choice) &&
                     lease.current(state.port) && current() && bridge.sameConnection()''')
    (folder/'FcModeDrain.inc').write_text(body)
    header = folder/'Y700Dp.h'
    s = once(header.read_text(), '    uint32_t rejected=0;', '''    uint32_t rejected=0;
    // EDID filtering and link changes can assign a different timing to the
    // same catalogue slot. Never hide a different raster on its number alone.
    erhaidpext::Timing refusedTiming[erhaidpext::kLimit]{};''')
    s = once(s,'''failed.id-DpExternalModes::kFirstTimingId<erhaidpext::kLimit)
                rejected |= 1u<<(failed.id-DpExternalModes::kFirstTimingId);''',
               '''failed.id-DpExternalModes::kFirstTimingId<erhaidpext::kLimit) {
                const auto index=failed.id-DpExternalModes::kFirstTimingId;
                refusedTiming[index]=failed;
                rejected |= 1u<<index;
            }''')
    s = once(s,'''if (t.id!=next.activeId && index<erhaidpext::kLimit && (rejected&(1u<<index))) continue;''',
               '''if (index<erhaidpext::kLimit && (rejected&(1u<<index))) {
                    if (t.id!=next.activeId && t==refusedTiming[index]) continue;
                    rejected &= ~(1u<<index);
                }''')
    header.write_text(s)

def exercise(dp, expect_before=False):
    """Same existing compiled FC worker/GOP fixture on either staged tree; training is mocked."""
    work=dp/'stop-host'
    source=(work/'drain.cpp').read_text()
    source=once(source,'unsigned chosen=0, order[16]={};','unsigned chosen=0, refused1=0, refused2=0, order[16]={};')
    source=once(source,'        running=start && !fail;', '''        const bool refused=chosen && (chosen==refused1 || chosen==refused2);
        if (start && refused && delayFailure) stopping=true;
        running=start && !fail && !refused;''')
    source=once(source,'#include "test_dp_modes.inc"', '#include "test_dp_modes.inc"\n#include "mode-restore-cases.inc"')
    source=once(source,'    if (!strcmp(argv[1], "query"))', '''    if (!strncmp(argv[1],"restore-",8)) return fcModeCase(dp,pan,argv[1]+8);
    if (!strcmp(argv[1], "query"))''')
    (work/'fc-mode-worker.cpp').write_text(source)
    common=ROOT/'y700-macos/drivers'
    folders=[HERE,HERE.parent,dp/'drivers/soc/dp',dp/'drivers/soc/display/NativeGopDisplay',dp,common/'common/include',
             common/'soc/usb/Sm8750Dwc3',ROOT/'y700_usb3/coexist',ROOT/'y700_usb3',ROOT/'y700_usb3/dp_audio',
             ROOT/'y700_dp',ROOT/'y700_dual',next((common/'soc/power').glob('*/PortEvents.h')).parent]
    for dock in [False,True]:
        out=work/('mode-worker-dock' if dock else 'mode-worker-ordinary')
        sp.run([os.environ.get('Y700_HOST_CXX',os.environ.get('CXX','c++')),'-std=c++20','-O1',
                '-Wall','-Wextra','-Werror','-fsanitize=address,undefined','-fno-sanitize-recover=all',
                '-DY700_TURNIP_DP','-DPORT_MODEL',*(['-DY700_DOCK_SLEEP'] if dock else []),
                *(x for d in folders for x in ['-I',d]),work/'fc-mode-worker.cpp',ROOT/'y700_peripherals/ports.cpp',
                work/'events.o','-o',out],check=True)
        historical={'direct':(8,2),'delayed':(14,2),'both-fail':(8,1),'reattach':(12,0),'reuse-id':(8,3)}
        for scenario,(checks,old_mismatches) in historical.items():
            r=sp.run([out,'restore-'+scenario],timeout=30,stdout=sp.PIPE,stderr=sp.STDOUT,text=True)
            print(('dock' if dock else 'ordinary')+': '+r.stdout,end='',flush=True)
            mismatches=old_mismatches if expect_before else 0
            expected=int(bool(mismatches))
            state='MISMATCH' if expected else 'PASS'
            marker=f'FC mode test {scenario}: {state} checks={checks} mismatches={mismatches}'
            if r.returncode!=expected or r.stdout.splitlines()[-1:]!=[marker] or strictlog.DIAG.search(r.stdout.encode()):
                raise RuntimeError('unexpected FC result / no completed scenario: '+scenario+': '+str(r.returncode))

if __name__=='__main__':
    import argparse
    p=argparse.ArgumentParser()
    p.add_argument('--staged-dp',type=Path,required=True,help='dp subdirectory from a completed --display-out')
    p.add_argument('--prior',action='store_true',help='verify exact known old mismatches')
    args=p.parse_args()
    exercise(args.staged_dp.resolve(),args.prior)
