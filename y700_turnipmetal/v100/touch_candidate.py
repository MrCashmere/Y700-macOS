# SPDX-License-Identifier: LicenseRef-MITNC-1.0
"""FC actual NT36536 worker retirement: lost pen release on valid frame deadline."""
import io
import json
import os
from pathlib import Path
import shutil
import subprocess as sp
import tarfile
import tomllib
import strictlog
HERE=Path(__file__).parent
BASE='7fd1e81b41c9795f7cb82776fdac843db0c66813'
TOUCH='y700-macos/drivers/board/erhai/touch'

def edit(s,a,b):
    if s.count(a)!=1:raise ValueError('unexpected pinned FC touch source '+a[:65])
    return s.replace(a,b)

def stage(root,system,out):
    # Confirm the pinned source's pen inactivity contract before adapting it.
    pin=tomllib.loads((HERE / 'inputs.toml').read_text())['system']['commit']
    reference=sp.check_output(['git','--no-replace-objects','-C',system,'show',
        pin+':drivers/board/erhai/touch/PenFrame.h'],text=True)
    if reference.count('constexpr uint32_t kPenGoneMs = 100;')!=1:raise ValueError('upstream timeout changed')
    paths=(TOUCH,'y700-macos/drivers/common/include','y700-macos/drivers/common/tlmm',
        'y700-macos/drivers/common/irq','y700-macos/boards/erhai/board.toml','y700-macos/tests/host-tests.toml')
    src=sp.check_output(['git','--no-replace-objects','-C',root,'archive',BASE,'--',*paths])
    out.mkdir()
    with tarfile.open(fileobj=io.BytesIO(src)) as a:a.extractall(out,filter='data')
    touch=out/TOUCH
    shutil.copyfile(HERE/'FcPenRange.h',touch/'FcPenRange.h')
    p=touch/'Nt36536.cpp';s=p.read_text()
    s=edit(s,'#include "StylusHid.h"','#include "StylusHid.h"\n#include "FcPenRange.h"')
    s=edit(s,'    erhaitouch::stylus::NtPen penCodec{};',
               '    erhaitouch::stylus::NtPen penCodec{};\n    erhaitouch::stylus::FcPenRange penRange{};')
    s=edit(s,'    bool releasePen(){','    bool releasePen(){\n        penRange.clear();')
    # Move the actual existing pen parse/rotation/report path to a small
    # member so the exact compiled body can also exercise the timeout logic.
    start=s.index('    if(penActive){\n        const uint8_t penId = frame[65];')
    end=s.index('\n    InjectPoint pts[10];',start)
    block=s[start:end]
    if not block.endswith('\n    }'):raise ValueError('changed pen dispatch')
    body=block[block.index('\n')+1:-len('\n    }')]
    body=edit(body,'penCodec.decodeFrame(frame, sizeof(frame), sample)','penCodec.decodeFrame(frame, size, sample)')
    body=edit(body,'        if (kind == erhaitouch::stylus::PenDecode::Sample) {',
                   '        if (kind == erhaitouch::stylus::PenDecode::Sample) {\n            penRange.frame(now);')
    s=s[:start]+'    if(penActive) acceptPenFrame(frame, sizeof(frame), nowMs());'+s[end:]
    method='''    void acceptPenFrame(const uint8_t *frame, size_t size, uint64_t now) {
        if (size != 120 || !frame) return;
'''+body+'''
    }
    uint32_t settlePenDeadline(uint64_t now, uint32_t idleMs) {
        // Only a valid pen sample renews the range. Explicit lift, scan
        // changes, recovery, sleep and stop use the same FC release path.
        if (penRange.expire(now) && releasePen())
            __atomic_add_fetch(&penReleases, 1u, __ATOMIC_RELAXED);
        return penRange.waitMs(now, idleMs);
    }
'''
    s=edit(s,'    void sendPen(){',method+'    void sendPen(){')
    s=edit(s,'    return waitMs;\n}\n\nvoid ErhaiTouchHID::pollTick',
             '    return settlePenDeadline(nowMs(), waitMs);\n}\n\nvoid ErhaiTouchHID::pollTick')
    s=edit(s,'    const uint32_t leewayMs = clampedMs >= erhaitouch::kFallbackPollMs ? clampedMs / 8u : 0u;',
       '    const uint32_t leewayMs = !penRange.near && clampedMs >= erhaitouch::kFallbackPollMs ? clampedMs / 8u : 0u;')
    p.write_text(s)
    return p

def exercise(touch,out,cxx):
    root=touch.parents[3]
    manifest=tomllib.loads((root/'tests/host-tests.toml').read_text())['test']
    results={}
    for name in ('touch-stylus','touch-native','touch-irq','touch-wake','touch-spi-timing'):
        recipe,=[x['run'] for x in manifest if x['name']==name]
        dest=out/name;dest.mkdir()
        results[name]=strictlog.execute(['bash','-eo','pipefail','-c',recipe],out/(name+'.log'),cwd=root,
               env=dict(os.environ,OUT=str(dest)),timeout=180)
        print(name,results[name],flush=True)
        (out/'touch-suites.json').write_text(json.dumps(results,indent=2)+'\n')
    s=(touch/'Nt36536.cpp').read_text()
    start=s.index('    bool releasePen(){');end=s.index('    void sendPen(){',start)
    (out/'actual-pen-members.inc').write_text(s[start:end])
    build=[cxx,'-std=c++17','-O1','-Wall','-Wextra','-Werror','-fsanitize=address,undefined',
       '-fno-sanitize-recover=all','-I',touch,'-I',root/'drivers/common/include','-I',out,
       HERE/'touch-pen-deadline.cpp','-o',out/'touch-pen-deadline']
    compile_status=strictlog.execute(build,out/'touch-pen-build.log')
    if compile_status['status']!='PASS':
        results['touch-pen-deadline-build']=compile_status
        (out/'touch-suites.json').write_text(json.dumps(results,indent=2)+'\n')
        raise RuntimeError('FC exact pen method build failed')
    name='touch-pen-deadline'
    results[name]=strictlog.execute([out/name],out/(name+'.log'))
    print(name,results[name],flush=True)
    (out/'touch-suites.json').write_text(json.dumps(results,indent=2)+'\n')
    if any(r['status']!='PASS' for r in results.values()):raise RuntimeError('FC touch suite failed')
