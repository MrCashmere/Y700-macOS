# SPDX-License-Identifier: LicenseRef-MITNC-1.1
"""Offline only. Materialize compatible source, including the FC Mesa patch, not installables."""
import hashlib, io, json, os, shutil, subprocess as sp, sys, tarfile, tomllib
from pathlib import Path
HERE=Path(__file__).resolve().parent
ROOT=HERE.parents[1]
S='f54fbf6c57a8a744725562eb211d82712d6c9869'
G='13d1782c909ceb9c2be45ab45d6e3fd8f5826193'
M='410402205e4a54f6b596f30afbfa48903b2a574b'
HIST='938c627c8bab2ae669014a12ae5d832a34c94458'
ENV={**os.environ,'GIT_NO_LAZY_FETCH':'1','GIT_ALLOW_PROTOCOL':'','GIT_TERMINAL_PROMPT':'0','PYTHONDONTWRITEBYTECODE':'1'}
def git(p,*args):
    return sp.check_output(['git','--no-replace-objects','-C',p,*args],env=ENV)
def digest(p):return hashlib.sha256(p.read_bytes()).hexdigest()
def lock(p,commit):
    if git(p,'rev-parse','HEAD^{commit}').decode().strip()!=commit:raise ValueError('wrong revision: '+str(p))
    if git(p,'status','--porcelain','--untracked-files=all').strip():raise ValueError('dirty revision: '+str(p))
def export(repo,pin,paths,dest):
    src=git(repo,'archive',pin,'--',*paths);dest.mkdir(parents=True,exist_ok=False)
    with tarfile.open(fileobj=io.BytesIO(src)) as ar:
        if any(not (m.isfile() or m.isdir()) for m in ar):raise ValueError('source contains special file')
        ar.extractall(dest,filter='data')
def once(s,a,b):
    if s.count(a)!=1:raise ValueError('unexpected source at '+a[:65])
    return s.replace(a,b)
def overlay_graphics(repo,dest):
    lock(repo,G)
    # GPU user/kernel ABI headers and compiler generation move together. Nothing is installed.
    export(repo,G,('compiler','backend','driver','kernel','mesa','tests','tools','pins','gpu_abi.h','shader_abi.h',
                  'nir_commands.h','SurfacePixels.h','LICENSE','LICENSES','NOTICE','VERSION','bench'),dest)
    if tomllib.loads((dest/'pins/mesa.lock.toml').read_text())['source']['commit']!=M:raise ValueError('Mesa pin mismatch')
    if tomllib.loads((dest/'pins/metal-compiler.lock.toml').read_text())['llvm']['version']!='21.1.8':raise ValueError('LLVM pin mismatch')
    v100=HERE.parent/'v100'
    sp.run(['git','apply','--no-index','--whitespace=error',v100/'compiler-jobs.patch'],cwd=dest,env={**ENV,'GIT_CEILING_DIRECTORIES':str(dest.parent)},check=True)
    f=dest/'tests/compiler/gpu.cpp'; f.write_text(once(f.read_text(),'.align_mul = op->def.bit_size / 8)', '.align_mul = op->def.bit_size / 8u)'))
    f=dest/'tools/metal_backend.py';f.write_text(once(f.read_text(),"'display-info=disabled xlib-lease=disabled default_library=static'","'spirv-tools=disabled display-info=disabled xlib-lease=disabled default_library=static'"))
    series=dest/'mesa/series'; original=[x for x in series.read_text().splitlines() if x and not x.startswith('#')]
    if len(original)!=65 or len(set(original))!=65 or [p[:4] for p in original[-3:]]!=['0067','0068','0069']:raise ValueError('incomplete official patch series')
    fc='9001-fc-empty-work.patch';shutil.copyfile(v100/fc,dest/'mesa'/fc);series.write_text(series.read_text().rstrip()+'\n'+fc+'\n')
    shutil.copyfile(ROOT/'LICENSE',dest/'LICENSE-FC');shutil.copyfile(ROOT/'NOTICE',dest/'NOTICE-FC')
    return [*original,fc]
def video(out):
    # Start with the real FC video candidate, including portrait geometry and local resource ownership.
    sys.path.insert(0,str(HERE.parent/'v100'))
    import video_candidate
    v=video_candidate.stage(ROOT,out)
    h=v/'vt/Sm8750VideoVTEncoder.h';s=h.read_text()
    old=s[s.index('    uint32_t interval = maxKeyFrameInterval;'):s.index('\n  }',s.index('    uint32_t interval = maxKeyFrameInterval;'))]
    if hashlib.sha256(old.encode()).hexdigest()!=VIDEO_PRE:raise ValueError('unknown FC GOP preimage')
    h.write_text(once(once(s,'#include "Sm8750VideoVTWire.h"','#include "Sm8750VideoVTWire.h"\n#include "FcGopLimit.h"'),old,'    return y700v120::gopFrames(maxKeyFrameInterval,maxKeyFrameDurationMs,fps);'))
    shutil.copyfile(HERE/'FcGopLimit.h',h.parent/'FcGopLimit.h')
    return v
VIDEO_PRE='528de6891c00ee3c4207cdb649e2edcb4c9c3aea021e3a74f4e37d5a99f3555c'
def stage(system,graphics,mesa,out):
    rev=git(ROOT,'rev-parse','HEAD').decode().strip();lock(ROOT,rev)
    lock(system,S);lock(graphics,G)
    if tomllib.loads(git(system,'show',S+':pins/turnipmetal.lock.toml').decode())['source']['commit']!=G:raise ValueError('official system and graphics not paired')
    if git(mesa,'rev-parse',M+'^{commit}').decode().strip()!=M:raise ValueError('missing pinned Mesa')
    if out.exists() or any(out.is_relative_to(p.resolve()) for p in (ROOT,system,graphics,mesa)):raise ValueError('new output outside roots required')
    out.mkdir(parents=True);g=out/'graphics';patches=overlay_graphics(graphics,g)
    import importlib.util
    spec=importlib.util.spec_from_file_location('fc_mesa',HERE.parent/'v110/graphics/run.py');mod=importlib.util.module_from_spec(spec);spec.loader.exec_module(mod)
    checked=mod.mesa_check(mesa,g,patches,out)
    video(out/'fc-video')
    # v100 also exposes radio.py via its legacy source adapter; bind the
    # distinct 1.2 module by its exact path rather than Python's search order.
    spec=importlib.util.spec_from_file_location('fc_radio120_stage',HERE/'radio/run.py')
    radio=importlib.util.module_from_spec(spec);spec.loader.exec_module(radio)
    radio.stage_fc(out/'fc-radio')
    # Reference-only headers for independently validating external geometry and how touch events become ordinary key reports.
    export(system,S,('userland/osk/OskPolicy.h','userland/osk/TouchKeys.h','userland/osk/tests','drivers/soc/display/NativeGopDisplay/GopExternal.h','LICENSE','NOTICE'),out/'system-reference')
    record={'system':S,'graphics':G,'mesa':M,'patches':patches,'mesa_check':checked,'scope':'FC source candidate only',
            'default':'1.2.0/TM120','package_match':'0.17.1/TM03','device':'NOT RUN','target':'NOT BUILT','package':'NONE',
            'tree':git(ROOT,'rev-parse','HEAD^{tree}').decode().strip(),'commit':git(ROOT,'rev-parse','HEAD').decode().strip(),
            'files':{p.relative_to(out).as_posix():digest(p) for d in ('graphics','fc-video','fc-radio','system-reference') for p in sorted((out/d).rglob('*')) if p.is_file()}}
    lock(ROOT,rev)
    (out/'stage.json').write_text(json.dumps(record,indent=2,sort_keys=True)+'\n')
    return record
