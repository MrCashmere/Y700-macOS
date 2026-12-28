# SPDX-License-Identifier: LicenseRef-MITNC-1.0
"""FC VPU diagnostic fast path: retain first-error evidence and board-specific session ownership."""
import io
import json
import os
import shutil
from pathlib import Path
import subprocess as sp
import tarfile
import tomllib
import strictlog

HERE=Path(__file__).resolve().parent
BASE='7fd1e81b41c9795f7cb82776fdac843db0c66813'
VIDEO='y700-macos/drivers/soc/video'


def edit(s,a,b):
    if s.count(a)!=1:raise ValueError('unexpected FC video path '+a[:65])
    return s.replace(a,b)


def stage(root,out):
    raw=sp.check_output(['git','-C',root,'archive',BASE,'--',VIDEO,
         'y700-macos/drivers/common/mdt','y700-macos/drivers/common/scm','y700-macos/drivers/common/include','y700-macos/drivers/common/log',
         'y700-macos/boards/erhai/board.toml','y700-macos/pins/vendor-firmware.lock.toml','y700-macos/tests/host-tests.toml'])
    out.mkdir()
    with tarfile.open(fileobj=io.BytesIO(raw)) as a:a.extractall(out,filter='data')
    v=out/VIDEO
    p=v/'VideoSession.h';s=p.read_text()
    # Upstream 1.0 avoids formatting successful stream transitions. Keep all
    # FC-specific OPB/output-START evidence, first error, binary history,
    # firmware packet handling, memory/credit bounds and VT cleanup.
    for literal in ('      o.hw.note("V4 RELEASE_DONE','    o.hw.note("V4 phase ',
                    '              o.hw.note("V4 STOP port %u success',
                    '              o.hw.note("V4 CLOSE success'):
        spaces=len(literal)-len(literal.lstrip())
        s=edit(s,literal,' '*spaces+'if (qualificationTrace()) '+literal.lstrip())
    # Preserve FC's fatal/core failure, ownership, PSC and cancellation guards.
    # Only the two upstream documented per-picture errors may complete without
    # displaying a buffer. All actual RAW/token/credit checks still apply.
    s=edit(s,'            frameError = true;\n            fail(kErrHfi, type, flags, port, p[5], b[2]);',
        '            frameError = true;\n            if (type == 0x06000001 || !streaming) fail(kErrHfi, type, flags, port, p[5], b[2]);')
    s=edit(s,'    if (!v[7] && !noShow) {',
        """    // Never expose bytes of an unusable picture. Its already-validated RAW
    // loan still goes through the existing FC release/credit path.
    if (streaming && !cleanup && !r.error && frameError &&
        !(isVp9OrAv1 && noShow) && !(v[10] & 0x10000000)) {
      const uint64_t tok=uint64_t(v[8]) | (uint64_t(v[9]) << 32);
      if (!rawStarted || v[6] || b->readonly || outputCount == stream::Credits ||
          !ledger.picture(tok,b->index)) {
        fail(kErrHfi,Buffers,p[2],p[4],p[5],header); return;
      }
      outputs[(outputHead+outputCount)%stream::Credits]={tok,b->index,0,b->extSlot};
      ++outputCount; ++r.decoded; deadline=o.hw.nowUs()+5000000;
      return;
    }
    if (!v[7] && !noShow) {""")
    s=edit(s,'if (!rawStarted || v[6] || b->readonly || frameError) {',
             'if (!rawStarted || v[6] || b->readonly || (frameError && r.error)) {')
    s=edit(s,'if (!rawStarted || v[6] || b->readonly || frameError || !rec) {',
             'if (!rawStarted || v[6] || b->readonly || (frameError && r.error) || !rec) {')
    s=edit(s,'      if (!sessionRecoverable()) return abortCleanup(r.error ? r.error : kErrHfi);',
             '      if (!sessionRecoverable()) return abortCleanup(r.error ? r.error : kErrHfi);\n      routedError=0; // error was recorded; drain this owner through STOP/CLOSE')
    p.write_text(s)
    # Unlike the OnePlus host, FC refuses a duplicate Dbuf request for its
    # current token if no other frame owns it. Preserve that local behavior;
    # only reuse a surface already requested/owned and released by a null frame.
    helper=HERE/'SpareSurfaceCredits.h';shutil.copyfile(helper,v/'vt'/helper.name)
    p=v/'vt/Sm8750VideoVTHost.cpp';s=p.read_text()
    s=edit(s,'#include "Sm8750VideoVTContract.h"','#include "Sm8750VideoVTContract.h"\n#include "SpareSurfaceCredits.h"')
    s=edit(s,'  bool frameDbufSent[sm8750video::stream::Credits] = {};',
        '  bool frameDbufSent[sm8750video::stream::Credits] = {};\n  y700::video::SpareSurfaceCredits<sm8750video::stream::Raws> spares;')
    s=edit(s,'          if(s->tiles)emitTile(s,unsigned(fIdx),0,false);else emitFrame(s,0);',
      '          if(!(flags&2)&&!s->tiles&&s->frameDbufSent[fIdx]&&!s->spares.offer()){failure(s,75,kBadState);break;}\n          if(s->tiles)emitTile(s,unsigned(fIdx),0,false);else emitFrame(s,0);')
    s=edit(s,'      if(freeIdx>=0){\n        IOLockLock(s->lock);','      if(freeIdx>=0||s->spares.available()){\n        IOLockLock(s->lock);')
    s=edit(s,'        if(pickIdx>=0){\n          s->frameDbufSent[pickIdx]=true;\n          if(!pickNoOut){s->zcDbufPending=true;',
      '        const bool spare=pickIdx>=0&&s->spares.claim(!pickNoOut);\n        if(freeIdx<0&&!spare)pickIdx=-1;\n        if(pickIdx>=0){\n          s->frameDbufSent[pickIdx]=true;\n          if(!spare&&!pickNoOut){s->zcDbufPending=true;')
    s=edit(s,'        if(pickIdx>=0){\n          progress=true;\n          if(pickNoOut){',
        '        if(pickIdx>=0){\n          progress=true;\n          if(spare)continue;\n          if(pickNoOut){')
    s=edit(s,'  for(unsigned i=0;i<sm8750video::stream::Credits;++i)s->frameDbufSent[i]=false;',
        '  for(unsigned i=0;i<sm8750video::stream::Credits;++i)s->frameDbufSent[i]=false;\n  s->spares.clear();')
    p.write_text(s)
    test=v/'tests/stream_host.cpp';s=test.read_text()
    s=edit(s,'unsigned index=64,bool unknown=false) {','unsigned index=64,bool unknown=false,uint32_t info=0) {')
    s=edit(s,'    reply({packet(Buffers,0,2,5,b),packet(0x03000162,0,2,1,{picture})});',
        '    std::vector<Words> parts={packet(Buffers,0,2,5,b),packet(0x03000162,0,2,1,{picture})};\n    if(info)parts.push_back(packet(info,2,2,0));reply(parts);')
    s=edit(s,'int main() { preparedInputTests();', (HERE/'video-corrupt.inc').read_text()+'\nint main() { testFcPictureRecovery();preparedInputTests();')
    test.write_text(s)
    test=v/'tests/bringup_host.cpp'
    old=test.read_text()
    test.write_text(edit(old,'int main()\n{','''static void testFcQualificationTrace() {
  Run f(5);
  session::SelfTest<Bringup<Model>> tx(*f.b,f.b->ladder.layout);
  const auto phaseCount=[&](){
    unsigned n=0;for(const auto &line:f.m->lines) if(line.find("V4 phase ")!=std::string::npos) ++n;
    return n;
  };
  tx.layout.general=true;
  tx.streaming=false;
  tx.stage(session::Input);
  CHECK(phaseCount()==1 && tx.r.stage==session::Input);
  tx.streaming=true;
  tx.stage(session::Output);
  CHECK(phaseCount()==1 && tx.r.stage==session::Output);
  tx.layout.general=false;
  tx.stage(session::StopRaw);
  CHECK(phaseCount()==2 && tx.r.stage==session::StopRaw);
  tx.layout.general=true;
  CHECK(tx.fail(kErrHfi,0x123) == kErrHfi);
  CHECK(tx.r.error==kErrHfi && tx.r.errorType==0x123 && f.m->logged("V4 first-error"));
  CHECK(phaseCount()==2);
}

int main()
{
  testFcQualificationTrace();'''))
    import portrait_encode
    portrait_encode.apply(v)
    portrait_encode.tests(v)
    return v


def exercise(v,out):
    root=v.parents[2]
    manifest=tomllib.loads((root/'tests/host-tests.toml').read_text())['test']
    results={}
    for name in ('video-bringup','video-zerocopy','video-encode','video-irq'):
        recipe,=[x['run'] for x in manifest if x['name']==name]
        build=out/name;build.mkdir()
        results[name]=strictlog.execute(['bash','-eo','pipefail','-c',recipe],out/(name+'.log'),
            cwd=root,env=dict(os.environ,OUT=str(build),PYTHONDONTWRITEBYTECODE='1'),timeout=420)
        print(name,results[name],flush=True)
        (out/'video-suites.json').write_text(json.dumps(results,indent=2)+'\n')
    cxx=os.environ.get('CXX','c++')
    sp.run([cxx,'-std=c++17','-O1','-Wall','-Wextra','-Werror','-fsanitize=address,undefined','-fno-sanitize-recover=all',
            '-I',v,'-I',v/'vt',HERE/'video-spares.cpp','-o',out/'video-spares'],check=True)
    results['video-spares']=strictlog.execute([out/'video-spares'],out/'video-spares.log')
    (out/'video-suites.json').write_text(json.dumps(results,indent=2)+'\n')
    if any(x['status']!='PASS' for x in results.values()):raise RuntimeError('actual FC VPU model failed; see logs')
