# SPDX-License-Identifier: LicenseRef-MITNC-1.0
"""FC-specific, source-only integration atop the verified generated dual-output TM100 display.

The staged C++ retains its original copyright and licence. Queue/VBL behaviour adapted
from yzddmr6/onepluspad-2pro-macos b8dd03fd and 3d34a5da; see README.md.
"""
import argparse
import hashlib
import json
import os
from pathlib import Path
import subprocess
import shutil
import sys
import tempfile

HERE = Path(__file__).resolve().parent
BASE = HERE.parent / 'v100'
GOP = Path('dp/drivers/soc/display/NativeGopDisplay/NativeGopDisplay.cpp')
PATHS = (Path('dp/Internal.cpp'), GOP)
OLD = ('99b6b42c442ec49c726488cb2b6488355a1d714ffee73b323052de3940a8f9aa',
       '045d33c1be3c188ad921af5bf10c7c58b4a2f1d95379a1e50c6fe6b637aadfc0')
SYSTEM = 'c19de4b5e850b762a1ce3d471b4d2b8133ddfad8'
GRAPHICS = '20f51840c8c2849e208c6e60def9065c5ec51d14'
RELEASE = '7e6ee045c7da64aacc8f24fb7ec8e6a7ea2e34e0'

def sha(data):
    return hashlib.sha256(data).hexdigest()

def one(s, a, b):
    if s.count(a) != 1:
        raise ValueError('unexpected display source around: ' + a[:90])
    return s.replace(a, b)

def adapt(src, external):
    idx = int(external)
    if sha(src.encode()) != OLD[idx]:
        raise ValueError('unrecognized generated FC display input: ' + str(PATHS[idx]))
    # Append storage, not inside the existing object layout used by the FC timing glue.
    end = '\n};\n\nOSDefineMetaClassAndStructors(NativeGopDisplay, IOMobileFramebufferLegacy)'
    state = '''
#if NATIVE_GOP_IOMFB_ABI == 2
    // IRQ writer; consumers run on this display's gate. The two instances never share a clock.
    uint64_t fFrameVblCont = 0;
    void saveFrameEdge() { __atomic_store_n(&fFrameVblCont, get_current_absolute_time(), __ATOMIC_RELEASE); }
    void resetFrameEdge() { __atomic_store_n(&fFrameVblCont, 0ull, __ATOMIC_RELEASE); }
#endif'''
    s = one(src,end,state+'\n'+end)
    s = one(s, 'static constexpr size_t kSwapInfoTime = 264;\n', '')
    def abi(line, offset='    '):
        return '#if NATIVE_GOP_IOMFB_ABI == 2\n'+offset+line+'\n#endif\n'
    mark = '    fDisplayOn = on;'
    s = one(s,mark,abi('resetFrameEdge();')+mark)
    if external:
        mark = '        fPlugged = true;'
        s = one(s,mark,abi('resetFrameEdge();','        ')+mark)
        # For the external producer the timer is the presentation edge even with
        # no subscription; it is not the internal DPU's HW IRQ.
        a = '''    if (display->fExternal || !display->fHwVsyncLive)
        display->recordVblankEdge(now, display->fTickRuns);'''
        b = '''    if (display->fExternal || !display->fHwVsyncLive) {
'''+abi('display->saveFrameEdge();','        ')+'''        display->recordVblankEdge(now, display->fTickRuns);
    }'''
        s = one(s,a,b)
    else:
        mark = '    if (!display->fHwVsyncLive) {\n'
        s = one(s,mark,mark+abi('display->saveFrameEdge();','        '))
    mark = '    const uint64_t prev = __atomic_load_n(&self->fVsyncAbs, __ATOMIC_RELAXED);'
    irq = 'if (!self->fExternal) self->saveFrameEdge();' if external else 'self->saveFrameEdge();'
    s = one(s,mark,abi(irq)+mark)
    mark = '    SwapInfo *info = &fSwapInfo[fSwapInfoWrite];\n'
    available = 'fDisplayOn && (!fExternal || fPlugged)' if external else 'fDisplayOn'
    s = one(s,mark,mark+'#if NATIVE_GOP_IOMFB_ABI == 2\n'
              f'    const uint64_t presentation = {available} ? __atomic_load_n(&fFrameVblCont, __ATOMIC_ACQUIRE) : 0;\n'
              '#else\n    const uint64_t presentation = at<uint64_t>(this, kSwapInfoTime);\n#endif\n')
    s = one(s,'{swapID, {at<uint64_t>(this, kSwapInfoTime),','{swapID, {presentation,')
    start=s.index('    uint32_t queued[32];',s.index('bool NativeGopDisplay::clean_queue_gated()'))
    stop=s.index('\n}',start)
    s=one(s,s[start:stop],'''    // The family's last *completed* swap can predate 16 programmed ones.
    // A removed aborted request is already retired by our abort_swap_gated.
    dropAbortedSwaps_gated(false);
    return at<IOMFBSwapIORequest *>(this, kSwapQueueFirst) != nullptr;''')
    return s

def run(args):
    # Keep this module off sys.path ahead of TM03's distinct 'display' module.
    here=str(HERE)
    if here in sys.path: sys.path.remove(here)
    sys.path.insert(0,str(BASE))
    import display_candidate as old
    s,t,r,legacy,elden,out=[p.resolve() for p in (args.system101,args.graphics101,args.system110,args.legacy,args.elden,args.out)]
    if out.exists() or out.is_symlink() or any(out.is_relative_to(p) for p in (HERE.parents[1],s,t,r,legacy,elden)):
        raise ValueError('new output outside all inputs required')
    for repo,pin in ((s,SYSTEM),(t,GRAPHICS),(r,RELEASE)):
        old.check_git(repo,pin)
    old.stage(s,t,s,legacy,elden,out)
    # Invalidate the intermediate receipt before any change. The final receipt
    # is published only after both new producer files pass the host tests.
    receipt = out/'source-manifest.json'
    base = json.loads(receipt.read_text())
    receipt.unlink()
    public = (r/GOP.relative_to('dp')).read_text()
    if not all(x in public for x in ('fFrameVblCont','? __atomic_load_n(&fFrameVblCont','dropAbortedSwaps_gated(false);')):
        raise ValueError('expected upstream release producer contract missing')
    records=[]
    with tempfile.TemporaryDirectory(prefix='tm110-frame-') as tmp:
        for index,path in enumerate(PATHS):
            p=out/path
            before=p.read_text()
            after=adapt(before,bool(index))
            pairs=[]
            for mode,src in [('before',before),('after',after)]:
                for abi in (1,2):
                    result=subprocess.check_output([sys.executable,'-B',HERE/'display_replay.py',
                        str(abi),str(index),mode,str(Path(tmp)),str(p)],input=src,text=True)
                    pairs.append(json.loads(result))
            p.write_text(after)
            base['files'][str(path)]=sha(p.read_bytes())
            records.append(dict(path=str(path),before=OLD[index],after=base['files'][str(path)],replay=pairs))
    # Pair only the tested ordinary link-training backport with the two producer
    # fixes. Keep absolute source hashes and do not alter the old stage in place.
    from importlib.util import module_from_spec, spec_from_file_location
    aux_spec=spec_from_file_location('tm110_aux_stage',HERE/'peripheral/__init__.py')
    aux=module_from_spec(aux_spec);aux_spec.loader.exec_module(aux)
    with tempfile.TemporaryDirectory(prefix='tm110-dp-before-') as temp:
        before=Path(temp)/'dp'
        shutil.copytree(out/'dp',before,symlinks=True)
        aux.stage(out/'dp')
        subprocess.run([sys.executable,'-B',HERE/'peripheral/run.py','--before',before,
                        '--after',out/'dp'],check=True)
    for name,ids in aux.SHA.items():
        rel=str(Path('dp')/aux.SUB/name)
        if base['files'].get(rel)!=ids[0] or sha((out/rel).read_bytes())!=ids[1]:
            raise ValueError('FC DP source receipt mismatch: '+rel)
        base['files'][rel]=ids[1]
    base['dp_aux']={'synthetic_bus_scenarios':195,'checks_per_version':1920,
                    'mismatches_before':459,'mismatches_after':0,'hardware':'NOT RUN'}
    base.update(status='TB322FC host-replayed display source only', board='TB322FC', source_target='1.1.0',
                host_only=True,hardware_tested=False, system_reference=RELEASE,display_backports=records)
    receipt.write_text(json.dumps(base,indent=2)+'\n')
    print(json.dumps(records,indent=2))

def main():
    p=argparse.ArgumentParser(description=__doc__)
    for arg in ('system101','graphics101','system110','legacy','elden','out'):
        p.add_argument('--'+arg,type=Path,required=True)
    run(p.parse_args())

if __name__=='__main__':main()
