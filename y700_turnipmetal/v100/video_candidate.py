# SPDX-License-Identifier: LicenseRef-MITNC-1.0
"""FC VPU diagnostic fast path: retain first-error evidence and board-specific session ownership."""
import io
import json
import os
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
         'y700-macos/drivers/common/mdt','y700-macos/drivers/common/scm','y700-macos/drivers/common/include',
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
    p.write_text(s)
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
    return v


def exercise(v,out):
    root=v.parents[2]   # y700-macos
    recipe,=[x['run'] for x in tomllib.loads((root/'tests/host-tests.toml').read_text())['test'] if x['name']=='video-bringup']
    build=out/'test';build.mkdir()
    report=strictlog.execute(['bash','-eo','pipefail','-c',recipe],out/'video-bringup.log',
                             cwd=root,env=dict(os.environ,OUT=str(build),PYTHONDONTWRITEBYTECODE='1'),timeout=420)
    (out/'video-result.json').write_text(json.dumps(report,indent=2)+'\n')
    print(report,flush=True)
    if report['status']!='PASS':raise RuntimeError('actual FC VPU model failed; see log')
