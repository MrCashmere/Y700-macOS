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
    # Only the internal panel owns this sleep/scanout state. Never park
    # the external DP producer or its pending DMA completion here.
    sp.run(['git', 'apply', '--no-index', '--whitespace=error', HERE/'blank-wake.patch'], cwd=dp, check=True)
    # Only the ordinary worker uses the new settle policy. DpHotplug::hpd
    # and FC's existing confirmed stop/drain/DSC transaction stay unchanged.
    dp_relock(dp)
    import dp_mode_restore
    dp_mode_restore.prepare(dp)
    from panel_color import prepare_color
    prepare_color(out/"color", legacy, sysref)
    # Full generated driver source inventory; keep original licensing files.
    out.joinpath('LICENSE').write_bytes((ROOT/'LICENSE').read_bytes())
    out.joinpath('NOTICE').write_bytes((ROOT/'NOTICE').read_bytes())
    shutil.copytree(ROOT/'LICENSES',out/'LICENSES')
    for name,source in [('FC-display',ROOT/'y700-macos'/GOP.parent.parent/'LICENSE'),('upstream-display',legacy/GOP.parent.parent/'LICENSE')]:
        if source.is_file(): shutil.copyfile(source,out/('LICENSE-'+name))
    files={str(p.relative_to(out)):hashlib.sha256(p.read_bytes()).hexdigest() for p in sorted(out.rglob('*')) if p.is_file()}
    (out/'source-manifest.json').write_text(json.dumps(dict(status='source candidate only',legacy=LEGACY,elden=ELDEN,files=files),indent=2)+'\n')
    print('PASS full FC display source stage, fixed frame/layout/IOSurface contracts',flush=True)


def dp_relock(dp):
    folder=dp/'drivers/soc/dp'
    def edit(path,a,b):
        text=path.read_text()
        if text.count(a)!=1:raise ValueError('unexpected FC DP relock source '+a[:55])
        path.write_text(text.replace(a,b))
    shutil.copyfile(HERE/'DpRelock.h',folder/'DpRelock.h')
    p=folder/'DpHotplug.h'
    edit(p,'#include "Transport.h"','#include "Transport.h"\n#include "DpRelock.h"')
    edit(p,'  const uint8_t *audioEdid(size_t &n) const {',
       """  template <class Io> y700::dp::IrqSample relockSample(Io &io) {
    if (status_!=DpHotplugStatus::Active || !readIrq(io)) return {};
    const bool branch=caps_.hasSinkCount();
    return {true,!branch||lastIrq_.sinkCount==1,lastIrq_.linkHealthy,
      branch&&lastIrq_.downstreamChanged,branch&&lastIrq_.sinkCount>1};
  }
  const uint8_t *audioEdid(size_t &n) const {""")
    p=folder/'Sm8750DpBridge.h'
    edit(p,'        return sameConnection() && fLinkUp && fHotplug.healthyIrq(fIo) && dscHealthy();',
      """        const auto current=[this]{return sameConnection() && y700_dp_current() && sameConnection();};
        if(!fLinkUp || !current())return false;
        const bool locked=y700::dp::waitStable([this]{return fHotplug.relockSample(fIo);},current,
            [](unsigned ms){IOSleep(ms);});  // do not spin IODelay for 1.5 s
        return locked && current() && dscHealthy() && current();""")
    p=folder/'Sm8750Dp.cpp'
    edit(p,'        if (retrain && !stopped && !stopVideo(true)) {',
         '        if (!bridge.sameConnection()) return false; // settle may sleep across the port generation\n        if (retrain && !stopped && !stopVideo(true)) {')
    p=folder/'tests/dp_d0_host.cpp'
    # FC filterModes reserves CTA1080p60 for recovery and synthesizes another
    # legal CTA RGB timing (1080p120) from the same EDID. Preserve the full
    # geometry/clock catalog, not the unadapted OnePlus count/order.
    expected='''  CHECK(port.modes().count == 4);
  const uint32_t clocks[]={148500000,241500000,297000000,297000000};
  const unsigned widths[]={1920,2560,3840,1920},heights[]={1080,1440,2160,1080};
  for(size_t i=0;i<4&&i<port.modes().count;++i)
    CHECK(port.modes().modes[i].pixelHz==clocks[i]&&port.modes().modes[i].horizontal.active==widths[i]&&port.modes().modes[i].vertical.active==heights[i]);'''
    edit(p,'  CHECK(port.modes().count == 3 && port.modes().modes[0].pixelHz == 241500000);',expected)
    edit(p,'int main()\n{',(HERE/'dp-relock.inc').read_text()+'\nint main()\n{\n  testFcIrqRelock();')

def relock_test(dp):
    folder=dp/'drivers/soc/dp'
    cxx=os.environ.get('Y700_HOST_CXX',os.environ.get('CXX','c++'))
    flag=['-std=c++20','-O1','-Wall','-Wextra','-Werror','-fsanitize=address,undefined','-fno-sanitize-recover=all']
    binary=dp/'fc-dp-relock'
    common=ROOT/'y700-macos/drivers'
    flag.append('-DY700_TURNIP_DP')
    includes=[HERE.parent,folder,dp/GOP.parent,dp,common/'common/include',common/'soc/usb/Sm8750Dwc3',
              ROOT/'y700_usb3/coexist',ROOT/'y700_usb3',ROOT/'y700_usb3/dp_audio',ROOT/'y700_dp']
    sp.run([cxx,*flag,*(arg for item in includes for arg in ('-I',item)),
            folder/'tests/dp_d0_host.cpp','-o',binary],check=True)
    sp.run([binary],check=True)

def test(lane,out):
    import panel,external,test_color,test_cursor_queue,test_cursor_dirty,test_bands
    flip=out/'panel';dp=out/'dp'
    if lane=='panel':
        panel.test(flip)
    elif lane=='dp':
        external.test(dp)
        relock_test(dp)
        import dp_mode_restore
        dp_mode_restore.exercise(dp)
    elif lane=='cursor':
        test_cursor_queue.test(dp,(dp/'Internal.cpp').read_text())
        test_cursor_dirty.test(flip,(dp/'Internal.cpp').read_text())
    elif lane=='color':
        test_color.test(out/'color-model', prepared=out/'color', test_source=HERE/'panel-color.cpp')
    elif lane=='panel-frame-personalities':
        test_color.frames(dp)
    elif lane=='blank-wake':
        test_bands.test(dp,(dp/'Internal.cpp').read_text(),blank_only=True)
    elif lane=='bands':
        test_bands.test(dp,(dp/'Internal.cpp').read_text())
        test_bands.test(dp,(dp/external.GOP).read_text(),external=True)
    else:raise ValueError('unknown lane')


def exercise(out):
    result={}
    lanes=('panel','dp','cursor','color','bands','blank-wake')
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
