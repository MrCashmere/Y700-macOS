# SPDX-License-Identifier: LicenseRef-MITNC-1.0
"""Re-stage the actual FC producer/dual-VIG consumer/DP sources with new five-slot ABI."""
import hashlib
import os
from pathlib import Path
import re
import shutil
import subprocess as sp
import sys
import json
import strictlog

HERE=Path(__file__).resolve().parent
ROOT=HERE.parents[1]
LEGACY='c5dee36fa8637bc6b558168fc0609f5ae8750547'
ELDEN='7852d821cf7c3cbd8ce0e70f8d89fdf22c5aaf76'
GOP=Path('drivers/soc/display/NativeGopDisplay/NativeGopDisplay.cpp')
FRAME=Path('drivers/soc/gpu/GpuFrame.h')
sys.path.insert(0,str(HERE.parent))


def check_git(repo,sha):
    if sp.check_output(['git','-C',repo,'rev-parse','HEAD'],text=True).strip()!=sha or sp.check_output(['git','-C',repo,'status','--porcelain']):
        raise ValueError('unchanged fixed display source checkout required')


def decls(repo):
    body=(repo/GOP).read_text()
    return [line for line in body.splitlines() if re.match(r'uint(32|64)_t ioSurface(PlaneElementWidth|PlaneElementHeight|CompressionTypeOfPlane|AllocSize)\(',line)]


def stage(s,t,sysref,legacy,elden,out):
    import panel
    import external
    check_git(legacy,LEGACY)
    check_git(elden,ELDEN)
    # FC's existing display overlay does not need to switch its scaler to
    # the other tablet's panel. The actual GPU frame/layout contracts are
    # byte-for-byte unchanged across the fixed GPU pins.
    for a,b in [(legacy/FRAME,s/FRAME),(legacy/'drivers/common/include/SurfacePixels.h',t/'SurfacePixels.h')]:
        if a.read_bytes()!=b.read_bytes(): raise ValueError('GPU display contract drift')
    if len(decls(legacy))!=4 or decls(legacy)!=decls(sysref):
        raise ValueError('changed IOSurface declarations; cannot retain FC display source')
    os.environ['Y700_ELDEN_SOURCE']=str(elden.resolve())
    os.environ['Y700_TM03']='1'
    out.mkdir(parents=True,exist_ok=False)
    flip=out/'panel'; panel.prepare(flip,legacy)
    # Real consumer translation unit, not a separate synthetic bandwidth
    # function. The include chain is local FC and resolves only v5 vote names.
    p=flip/'DpuFlip.cpp'
    p.write_text('#define Y700_TM100_SPLIT_VOTES 1\n'+p.read_text())
    shutil.copyfile(s/'drivers/common/include/Sm8750Bandwidth.h',flip/'Sm8750Bandwidth.h')
    for n in ('Bandwidth.inc','Bandwidth.h'):
        shutil.copyfile(HERE.parent/n,flip/n)
    (flip/'v100').mkdir()
    shutil.copyfile(HERE/'SplitScanout.h',flip/'v100/SplitScanout.h')
    shutil.copyfile(s/FRAME,flip/'GpuFrame.h')
    dp=out/'dp';dp.mkdir()
    for script in (ROOT/'y700_usb3/coexist/qhd240/dsc8/prepare.py',ROOT/'y700_dp/live.py'):
        sp.run([sys.executable,'-B',script,dp],cwd=script.parent,check=True)
    sp.run([sys.executable,'-B',HERE.parent/'display.py',dp,legacy],check=True)
    panel.check_headers(flip,dp)
    for src in (s/FRAME,t/'SurfacePixels.h',flip/'DpuUbwc.h',panel.I/'DpuHw.h'):
        shutil.copyfile(src,dp/src.name)
    external.prepare(dp)
    # Full generated driver source inventory; keep original licensing files.
    out.joinpath('LICENSE').write_bytes((ROOT/'LICENSE').read_bytes())
    out.joinpath('NOTICE').write_bytes((ROOT/'NOTICE').read_bytes())
    shutil.copytree(ROOT/'LICENSES',out/'LICENSES')
    for name,source in [('FC-display',ROOT/'y700-macos'/GOP.parent.parent/'LICENSE'),('upstream-display',legacy/GOP.parent.parent/'LICENSE')]:
        if source.is_file(): shutil.copyfile(source,out/('LICENSE-'+name))
    files={str(p.relative_to(out)):hashlib.sha256(p.read_bytes()).hexdigest() for p in out.rglob('*') if p.is_file()}
    (out/'source-manifest.json').write_text(json.dumps(dict(status='source candidate only',legacy=LEGACY,elden=ELDEN,files=files),indent=2)+'\n')
    print('PASS full FC display source stage, fixed frame/layout/IOSurface contracts',flush=True)


def test(lane,out):
    import panel,external,test_color,test_cursor_queue,test_cursor_dirty,test_bands
    flip=out/'panel';dp=out/'dp'
    if lane=='panel':
        panel.test(flip)
    elif lane=='dp':
        external.test(dp)
    elif lane=='cursor':
        test_cursor_queue.test(dp,(dp/'Internal.cpp').read_text())
        test_cursor_dirty.test(flip,(dp/'Internal.cpp').read_text())
    elif lane=='color':
        test_color.test(out/'color-model')
    elif lane=='panel-frame-personalities':
        test_color.frames(dp)
    elif lane=='bands':
        test_bands.test(dp,(dp/'Internal.cpp').read_text())
        test_bands.test(dp,(dp/external.GOP).read_text(),external=True)
    else:raise ValueError('unknown lane')


def exercise(out):
    result={}
    lanes=('panel','dp','cursor','color','bands')
    if sys.platform=='darwin':lanes+=('panel-frame-personalities',)
    for lane in lanes:
        result[lane]=strictlog.execute([sys.executable,'-B',__file__,'test',lane,out],
                                       out/(lane+'.log'),timeout=420)
        print(lane,result[lane],flush=True)
        (out/'display-verification.json').write_text(json.dumps(result,indent=2)+'\n')
    # The original panel_frames C fixture links real Apple CF/IOKit
    # frameworks (registry calls are mocked), unavailable on Linux.
    if sys.platform!='darwin':
        result['panel-frame-personalities']={'status':'BLOCKED','reason':'requires legitimate Apple SDK and framework runtime; no substitute'}
        (out/'display-verification.json').write_text(json.dumps(result,indent=2)+'\n')
    if any(x['status']=='FAIL' for x in result.values()): raise RuntimeError('display model failures retained')
if __name__=='__main__':
    if len(sys.argv)!=4 or sys.argv[1]!='test': raise SystemExit('internal display model invocation only')
    test(sys.argv[2],Path(sys.argv[3]))
