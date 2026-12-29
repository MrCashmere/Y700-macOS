# SPDX-License-Identifier: LicenseRef-MITNC-1.0
"""Quiesce an in-flight FC pen boost on suspend using the real local session."""
import io
import json
import os
from pathlib import Path
import subprocess as sp
import tarfile
import tomllib
import strictlog
HERE=Path(__file__).parent
BASE='7fd1e81b41c9795f7cb82776fdac843db0c66813'
UP=tomllib.loads((HERE / 'inputs.toml').read_text())['system']['commit']
P='drivers/board/erhai/pen-charger'

def one(s,a,b):
    if s.count(a)!=1:raise ValueError('unrecognized pinned FC pen charger source '+a[:50])
    return s.replace(a,b)

def stage(root,system,out):
    src=sp.check_output(['git','--no-replace-objects','-C',root,'archive',BASE,'--',
       'y700-macos/'+P,'y700-macos/drivers/soc/power/PenLink.h','y700-macos/drivers/common/tlmm',
       'y700-macos/boards/erhai/board.toml','y700-macos/tests/host-tests.toml'])
    out.mkdir()
    with tarfile.open(fileobj=io.BytesIO(src)) as a:a.extractall(out,filter='data')
    pen=out/'y700-macos'/P
    p=pen/'PenChargerSession.h';text=p.read_text()
    contract='''        const bool pendingNonZero = hadOtherInFlight && hboostReqCode_ != 0;
        if ((hboostActive_ || pendingNonZero) && hb.ready && hb.pd == activePd_) {'''
    ref=sp.check_output(['git','--no-replace-objects','-C',system,'show',UP+':'+P+'/PenChargerSession.h'],text=True)
    if ref.count(contract)!=1:raise ValueError('changed upstream suspend contract')
    p.write_text(one(text,'        if (hboostActive_ && hb.ready && hb.pd == activePd_) {',contract))
    # Only the suspend race regression, under the original BSD licence. Do
    # not import upstream's earlier deassertion of the physical off-state.
    ref=sp.check_output(['git','--no-replace-objects','-C',system,'show',UP+':'+P+'/tests/pen_charger.cpp'],text=True)
    start=ref.index('void testSuspendDuringInFlightHboostInitDropsRail()')
    end=ref.index('\n}  // namespace',start)
    test=ref[start:end]
    p=pen/'tests/pen_charger.cpp';text=p.read_text()
    local='''// FC-specific invariant: do not send a release into a different charger PD.
void testFcInitSuspendAfterPdChange()
{
    MockRig rig;
    Session s(rig.hw(), kBoardConfig);
    PenHboostState h{};
    h.ready=true;h.pd=1;
    const uint64_t now=100;
    (void)s.step(now,h,false);
    assert(s.status().phase==Phase::HboostInit && rig.hboostCodes.size()==1);
    h.pd=2;
    s.beginSuspend(now+1,h);
    assert(s.sleepAckReady() && rig.hboostCodes.size()==1);
    // The existing stock powerOff() drives all four lines low.
    assert(!rig.offState && !rig.swEn && !rig.sleep && !rig.scan && !rig.irqArmed);
}
'''
    p.write_text(one(one(text,'\n}  // namespace','\n// OnePlus '+UP+' (original BSD-2-Clause-Patent test)\n'+test+local+'\n}  // namespace'),
        '    puts("pen_charger host tests passed");',
        '    testSuspendDuringInFlightHboostInitDropsRail();\n    testFcInitSuspendAfterPdChange();\n    puts("FC in-flight pen rail release on same PD; changed-PD refusal; preserved GPIO order: PASS");\n    puts("pen_charger host tests passed");'))
    return pen

def exercise(pen,out):
    root=pen.parents[3]
    name='erhai-pen-charger'
    manifest=tomllib.loads((root/'tests/host-tests.toml').read_text())['test']
    recipe,=[x['run'] for x in manifest if x['name']==name]
    dest=out/name;dest.mkdir()
    result=strictlog.execute(['bash','-eo','pipefail','-c',recipe],out/(name+'.log'),cwd=root,
           env=dict(os.environ,OUT=str(dest)),timeout=180)
    print(name,result,flush=True)
    (out/'pen-charger-suites.json').write_text(json.dumps({name:result},indent=2)+'\n')
    if result['status']!='PASS':raise RuntimeError('FC pen charger suite failed')
