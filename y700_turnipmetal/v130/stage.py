# SPDX-License-Identifier: LicenseRef-MITNC-1.1
"""Export the paired public TM130 source cohort; never fall back to an installer."""
import hashlib
import importlib.util
import io
import json
import os
from pathlib import Path
import shutil
import subprocess
import tarfile
import tomllib

HERE = Path(__file__).resolve().parent
ROOT = HERE.parents[1]
S = '58fbb28c3de8e10b79753f79461ecf30169f9f17'
G = '59a4371f7d77ec0a1c6a22aea0a7f6aa04f89cd7'
M = '410402205e4a54f6b596f30afbfa48903b2a574b'
L = 'c5dee36fa8637bc6b558168fc0609f5ae8750547'
E = '7852d821cf7c3cbd8ce0e70f8d89fdf22c5aaf76'
ENV = {**os.environ, 'GIT_NO_LAZY_FETCH':'1', 'GIT_NO_REPLACE_OBJECTS':'1',
       'GIT_ALLOW_PROTOCOL':'', 'GIT_TERMINAL_PROMPT':'0', 'PYTHONDONTWRITEBYTECODE':'1'}
GRAPHICS_PATHS = ('compiler','backend','driver','kernel','mesa','tests','tools','pins',
                  'gpu_abi.h','shader_abi.h','nir_commands.h','SurfacePixels.h','LICENSE',
                  'LICENSES','NOTICE','VERSION','VERSION.license','bench')
B = Path('drivers/soc/gpu/Sm8750Gpu/board/Sm8750GpuBoard.cpp')
REFERENCE = ('drivers/soc/frametrace/FrameTrace.h','drivers/soc/display/NativeGopDisplay/GopExternal.h',
             'userland/osk/OskPolicy.h','userland/osk/TouchKeys.h','userland/osk/tests',
             'pins/turnipmetal.lock.toml','pins/kernel-build.lock.toml','LICENSE','LICENSES','NOTICE')

def module(name, path):
    spec = importlib.util.spec_from_file_location(name, path)
    mod = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(mod)
    return mod

def git(p,*args):
    return subprocess.check_output(['git','--no-replace-objects','-C',p,*args],env=ENV)
def text(p,*args):
    return git(p,*args).decode().strip()
def digest(p):
    return hashlib.sha256(p.read_bytes()).hexdigest()
def check(p,rev):
    if text(p,'rev-parse','HEAD^{commit}') != rev or git(p,'status','--porcelain','--untracked-files=all'):
        raise ValueError('require clean pinned source: '+str(p))
def fresh(out,inputs):
    if out.is_symlink() or out.exists() or any(out.resolve().is_relative_to(p.resolve()) for p in inputs):
        raise ValueError('fresh external output required: '+str(out))
def export(p,rev,paths,out):
    data = git(p,'archive',rev,'--',*paths)
    out.mkdir(parents=True)
    with tarfile.open(fileobj=io.BytesIO(data)) as t:
        if any(not (m.isfile() or m.isdir()) for m in t):
            raise ValueError('unexpected non-regular source')
        t.extractall(out,filter='data')
def once(s,a,b):
    if s.count(a)!=1:raise ValueError('unexpected source preimage: '+a[:65])
    return s.replace(a,b)
def inventory(out):
    paths=sorted(out.rglob('*'))
    if any(p.is_symlink() for p in paths):raise ValueError('unexpected link in source output')
    return {p.relative_to(out).as_posix():digest(p) for p in paths if p.is_file() and '.git' not in p.relative_to(out).parts}
def dump(path,value):
    path.write_text(json.dumps(value,indent=2,sort_keys=True,allow_nan=False)+'\n')
def pair(system,graphics):
    check(system,S);check(graphics,G)
    pin=tomllib.loads(git(system,'show',S+':pins/turnipmetal.lock.toml').decode())['source']
    if pin != {'url':'https://github.com/yzddmr6/TurnipMetal.git','commit':G}:raise ValueError('S130/G130 mismatch')
    if any(text(p,'show',r+':VERSION')!='1.3.0' for p,r in ((system,S),(graphics,G))):
        raise ValueError('unexpected upstream version')

def graphics_stage(graphics,out):
    export(graphics,G,GRAPHICS_PATHS,out)
    if tomllib.loads((out/'pins/mesa.lock.toml').read_text())['source']['commit']!=M:
        raise ValueError('wrong Mesa commit')
    if tomllib.loads((out/'pins/metal-compiler.lock.toml').read_text())['llvm']['version']!='21.1.8':
        raise ValueError('wrong LLVM release')
    if 'GpuAbiVersion = 3,' not in (out/'gpu_abi.h').read_text():
        raise ValueError('ABI3 required')
    v100 = HERE.parent/'v100'
    subprocess.run(['git','apply','--no-index','--whitespace=error',v100/'compiler-jobs.patch'],
                   cwd=out,env={**ENV,'GIT_CEILING_DIRECTORIES':str(out.parent)},check=True)
    p=out/'tests/compiler/gpu.cpp'
    p.write_text(once(p.read_text(),'.align_mul = op->def.bit_size / 8)', '.align_mul = op->def.bit_size / 8u)'))
    p=out/'tools/metal_backend.py'
    p.write_text(once(p.read_text(),"'display-info=disabled xlib-lease=disabled default_library=static'",
                                "'spirv-tools=disabled display-info=disabled xlib-lease=disabled default_library=static'"))
    p=out/'mesa/series'
    if text(graphics,'rev-parse',G+':mesa/series')!='c380d4d84fcc5b10af4c954e408e8b3946abac97':
        raise ValueError('unknown upstream patch ordering')
    patches=[s for s in p.read_text().splitlines() if s and not s.startswith('#')]
    if len(set(patches))!=66 or len(patches)!=66 or not patches[-1].startswith('0070-'):
        raise ValueError('incomplete upstream patch stack')
    fc='9001-fc-empty-work.patch'
    shutil.copyfile(v100/fc,out/'mesa'/fc);p.write_text(p.read_text().rstrip()+'\n'+fc+'\n')
    for f in ('LICENSE','NOTICE'):shutil.copyfile(ROOT/f,out/(f+'-FC'))
    module('tm130_fc_gpu_overlay',HERE/'gpu/overlay.py').apply(out)
    return patches+[fc]

def stage(system,graphics,mesa,legacy,elden,out):
    rev=text(ROOT,'rev-parse','HEAD^{commit}')
    check(ROOT,rev);pair(system,graphics);check(legacy,L);check(elden,E)
    if text(mesa,'rev-parse',M+'^{commit}') != M:raise ValueError('required Mesa Git object missing')
    fresh(out,(ROOT,system,graphics,mesa,legacy,elden))
    out.mkdir(parents=True)
    g=out/'graphics'
    patches=graphics_stage(graphics,g)
    mod=module('tm110_mesa',HERE.parent/'v110/graphics/run.py')
    receipt=mod.mesa_check(mesa,g,patches,out)
    board=module('fc_gpu_board_adapter',HERE.parent/'v120/gpu_target/run.py')
    dest=out/'fc-gpu-board';dest.mkdir()
    (dest/B.name).write_text(board.board_source(git(system,'show',S+':'+B.as_posix()).decode()))
    shutil.copyfile(HERE.parent/'v120/gpu_target/FcGpuBudget.h',dest/'FcGpuBudget.h')
    # Deliberately no fake FcVerifiedGpuInputs.h; it represents a separate, qualified FC board input.
    for source,label in ((ROOT,'project'),(system,'system'),(graphics,'graphics')):
        legal=out/'licenses'/label;legal.mkdir(parents=True)
        for f in ('LICENSE','NOTICE'):
            (legal/f).write_bytes(git(source,'show',text(source,'rev-parse','HEAD')+':'+f))
    export(system,S,REFERENCE,out/'system-reference')
    module('fc130_peripheral_stage',HERE/'peripherals/stage.py').stage_fc(system,out/'fc-video')
    module('fc130_thermal_stage',HERE/'systems/stage.py').stage_fc(system,out/'fc-thermal',legacy=legacy,elden=elden)
    module('fc120_preserved_radio',HERE.parent/'v120/radio/run.py').stage_fc(out/'fc-radio')
    rec={'stage_commit':rev,'source_tree':text(ROOT,'rev-parse','HEAD^{tree}'),'system':S,'graphics':G,'mesa':M,
         'board_inputs':{'legacy':L,'elden':E},'abi':3,'llvm':'21.1.8','patches':patches,'mesa_check':receipt,
         'files':inventory(out),'default_source':'1.3.0/TM130','historical_package':'0.17.1/TM03/26C62',
         'scope':'paired source export + FC board gates; hardware NOT RUN; Apple target NOT LINKED; package NONE'}
    check(ROOT,rev);pair(system,graphics);dump(out/'stage.json',rec)
    return rec
