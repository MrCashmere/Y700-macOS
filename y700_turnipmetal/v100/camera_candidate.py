# SPDX-License-Identifier: LicenseRef-MITNC-1.0
"""FC armed-target camera queue: reuse cache sync for AE on the same delivered RAW."""
import io
import json
import os
from pathlib import Path
import subprocess as sp
import sys
import tarfile
import tomllib
import strictlog

HERE=Path(__file__).parent
BASE='7fd1e81b41c9795f7cb82776fdac843db0c66813'
CAM='y700-macos/drivers/soc/camera'

def edit(s,a,b):
    if s.count(a)!=1:raise ValueError('unexpected pinned FC camera source '+a[:60])
    return s.replace(a,b)

def stage(root, out):
    # The older SoC camera tests use a different sensor pair and two DMA
    # targets. Keep them as a reference, separate from the FC driver.
    reference(root, out.parent/'camera_reference')
    if str(root) not in sys.path:
        sys.path.insert(0, str(root))
    from y700_camera import stage as elden
    elden.stage(out, calibrated=True)
    cam = out/'src/drivers/soc/camera'
    sp.run(['git', 'apply', '--no-index', '--whitespace=error', HERE/'camera-wake.patch'],
           cwd=out/'src', check=True)
    return cam


def reference(root,out):
    data=sp.check_output(['git','--no-replace-objects','-C',root,'archive',BASE,'--',CAM,
        'y700-macos/drivers/common/rpmh','y700-macos/drivers/common/include',
        'y700-macos/boards/erhai/board.toml','y700-macos/userland/camera-extension',
        'y700-macos/tests/host-tests.toml'])
    out.mkdir()
    with tarfile.open(fileobj=io.BytesIO(data)) as arc:arc.extractall(out,filter='data')
    cam=out/CAM
    p=cam/'CameraStream.h';s=p.read_text()
    s=edit(s,'      if (opt.liveDiagnostics && r_.bufDone <= 20) traceLiveFrame();',
      '''      if (opt.liveDiagnostics && r_.bufDone <= 20) traceLiveFrame();
      // FC's worker owns done_ until the next waitFrame/arm. liveFrame only
      // reads and copies it to a user-client slot (never maps or changes it).
      // Remember a whole-frame cache sync for this exact CPU-owned RAW.
      const bool delivered = !opt.liveProbeFrames && sofTicks_ && sequence_ > completedSequence_;''')
    s=edit(s,'      } else if (sofTicks_ && sequence_ > completedSequence_) {','      } else if (delivered) {')
    s=edit(s,'        aeSample(current);','        aeSample(current, delivered);')
    s=edit(s,'  uint32_t eMax() const { return mode_ ? (rear_ ? mode_->b : mode_->c) - xf().eMargin : xf().eDefault; }',
      '''  uint32_t eMax() const {
    const uint32_t cap = mode_ ? (rear_ ? mode_->b : mode_->c) - xf().eMargin : xf().eDefault;
    // Rear controlSensor already masks an odd exposure. Keep the AE search
    // limit identical to the value the real rear sensor can accept.
    return rear_ ? cap & ~1u : cap;
  }''')
    s=edit(s,'  uint32_t aeStride()','  uint32_t aeStride(bool payloadSynced = false)')
    s=edit(s,'      ops.cacheInvalidate(frame + from, r_.frameBytes - from);',
             '      if (!payloadSynced) ops.cacheInvalidate(frame + from, r_.frameBytes - from);')
    s=edit(s,'  void aeSample(AeStep &st)\n  {\n    const uint32_t bpl = raw10Bytes(r_.width), stride = aeStride();',
        '  void aeSample(AeStep &st, bool payloadSynced = false)\n  {\n    const uint32_t bpl = raw10Bytes(r_.width), stride = aeStride(payloadSynced);')
    s=edit(s,'        ops.cacheInvalidate(line, bpl);','        if (!payloadSynced) ops.cacheInvalidate(line, bpl);')
    p.write_text(s)
    # The existing T12 already proves no overlap with the other armed target.
    # Add an independent accounting of real full-frame and row invalidations.
    t=cam/'tests/camera_host.cpp';s=t.read_text()
    s=edit(s,'    unsigned overlaps = 0;\n    l.r.ops.invalidateHook =',
        '    unsigned overlaps = 0, fullSync=0, rowSync=0;\n    const unsigned rowBytes=raw10Bytes(front ? 1632 : 2104);\n    l.r.ops.invalidateHook =')
    s=edit(s,'      if (a < q + pair.payload && q < a + uintptr_t(n)) ++overlaps;',
        '''      if (a < q + pair.payload && q < a + uintptr_t(n)) ++overlaps;
      const uintptr_t base=reinterpret_cast<uintptr_t>(l.r.b.mem.data());
      if(n==pair.payload&&(a==base||a==base+pair.second))++fullSync;
      if(n==rowBytes && a>=base && a<base+pair.arena)++rowSync;''')
    s=edit(s,'    CHECK(res.ok && overlaps == 0 && res.aeCount > 0 && res.aeWrites > 0 && l.r.ops.missingSum == 0);',
        '''    CHECK(res.ok && overlaps == 0 && res.aeCount > 0 && res.aeWrites > 0 && l.r.ops.missingSum == 0);
    CHECK(fullSync==l.r.ops.liveFrames && rowSync==0);
    printf("FC camera CPU-owned RAW front=%u full_sync=%u AE_samples=%u duplicate_row_sync=%u\\n",front,fullSync,res.aeCount,rowSync);''')
    # An AE-only frame did not receive whole-frame sync. Keep all selective
    # row/tail invalidation there and verify it rather than blindly eliding it.
    s=edit(s,'  {   // T13: the bounded probe with two targets',
        '''  {   // The no-delivery path still invalidates real AE sample rows.
    LiveRun l(true);l.r.ops.liveLimit=0;l.opt.liveProbeFrames=10;l.opt.ae=true;
    unsigned rows=0;
    l.r.ops.invalidateHook=[&](const void*,uint64_t n){if(n==raw10Bytes(1632))++rows;};
    const auto &res=l.run();
    CHECK(res.ok && res.aeCount>0 && rows>=128 && l.r.ops.liveFrames==0);
    printf("FC camera AE-only retained row_sync=%u\\n",rows);
    verify(l.r.b);
  }
  {   // T13: the bounded probe with two targets''')
    t.write_text(s)
    return cam

def exercise(source, out):
    cam = source/'fc_camera/src/drivers/soc/camera'
    tree = source/'fc_camera/src'
    board = HERE.resolve().parents[1]
    common = board/'y700-macos/drivers/common'
    helper = board/'y700_camera'
    sp.run([sys.executable, '-B', helper/'model.py', cam/'tests/camera_host.cpp', out/'model.h'], check=True)
    # Compile the same live request gate used by the driver. The FC calibration
    # path is a live-only snapshot under the session lock, never a second sensor owner.
    driver = (cam/'Sm8750Camera.cpp').read_text()
    start = driver.index('void Sm8750Camera::serveLive(')
    admission = driver[driver.index('  const bool cancelled =', start):driver.index('  IOLockUnlock(gServeLock);', start)]
    fault = driver[driver.index('  const bool unsafe =', start):driver.index('  if (unsafe) {', start)]
    (out/'camera-admission.inc').write_text(
        'static bool cancel(bool gLiveStop, bool gSuspended, bool gHardwareUnsafe) {\n'+admission+
        '  return cancelled;\n}\nstatic bool latched(const StreamResult *result) {\n'+fault+'  return unsafe;\n}\n')
    for src in (HERE/'camera-wake.cpp', helper/'host.cpp', helper/'calibrated/test.cpp'):
        dest = out/('fc-'+src.stem)
        sp.run([os.environ.get('CXX','c++'), '-std=c++20', '-Wall', '-Wextra', '-Werror', '-O1',
                '-fsanitize=address,undefined', '-fno-sanitize-recover=all', '-I', cam, '-I', out,
                '-I', common/'include', '-I', common/'rpmh', '-I', tree/'userland/camera-extension',
                src, '-o', dest], check=True)
        sp.run([dest],check=True)
    root=source/'camera_reference/y700-macos'
    manifest=tomllib.loads((root/'tests/host-tests.toml').read_text())['test']
    result={}
    for name in ('camera','camera-extension-isp'):
        recipe,=[x['run'] for x in manifest if x['name']==name]
        dest=out/name;dest.mkdir()
        result[name]=strictlog.execute(['bash','-eo','pipefail','-c',recipe],out/(name+'.log'),cwd=root,
               env=dict(os.environ,OUT=str(dest)),timeout=450)
        print(name,result[name],flush=True)
        (out/'camera-suites.json').write_text(json.dumps(result,indent=2)+'\n')
    if any(r['status']!='PASS' for r in result.values()):raise RuntimeError('FC camera suite failed')
