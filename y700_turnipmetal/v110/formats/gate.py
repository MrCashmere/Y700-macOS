# SPDX-License-Identifier: LicenseRef-MITNC-1.0
"""Read-only TB322FC compositor format compatibility gate; never generates a target driver."""
import argparse
import hashlib
import json
import os
from pathlib import Path
import re
import subprocess
import sys
import tempfile

HERE = Path(__file__).resolve().parent
ROOT = HERE.parents[2]
PIN = ('20f51840c8c2849e208c6e60def9065c5ec51d14', '39d81f482b9b9487c342f113470ca6cd59a47a90',
       '7e6ee045c7da64aacc8f24fb7ec8e6a7ea2e34e0')
FC_INPUTS = {
    'fc-panel':'7206d43ed48dea7b106fb869cec9fecc818cfb59db724213b329e66fcd0e0e5a',
    'fc-dp':'08f1ad44b2661c3ea20eb0a09a2daf521c066e69cd42a516cefc92b09a74542d',
    'dma':'b1e230958fdbeb4070d1e2dbd4e227fd1f6560ba21b9719f68eb0774c70c46a4',
    'fc-image':'ec9a2920518636fb83e0da6a0519660b716c6d7aa6651e8220fcf2c7d0d6f7a5',
    'fc-surface':'5c26b46faf4d4eeaa64c8fe8e3e30971a2ac5223f2a957801bfb8cce5ca73680',
    'fc-layout':'970b68fcb8c86a75b3e227b53f0e133c470bea86d964b283faaebc5a78e0be98',
    'fc-link':'4f2c5c445559d054dcd2c0471160ce67a781a5c41d6217e7a1172d020df2bc7d',
    'fc-reg':'e422c6362f983ad638515929206b996d6695d121f96372474bce1f0e235ae9aa',
}
def check(p, sha):
    def git(*args):
        return subprocess.check_output(['git','-C',p,*args],text=True).strip()
    if git('rev-parse','HEAD') != sha or git('status','--porcelain'):
        raise ValueError(f'clean public source checkout required at {sha}')
def match(s, pattern):
    v = re.findall(pattern,s,re.S)
    if len(v)!=1: raise ValueError('source missing or ambiguous: '+pattern[:80])
    return v[0]
def fn(s, signature):
    return match(s, '('+re.escape(signature)+r'[^{};]*\{.*?\n\})')
def expr(s, name):
    return match(s, r'constexpr uint32_t '+name+r'\s*=\s*([^;]+);')
def pexpr(s):
    return match(s, r'hw\.wr\(b \+ kSrcFormat, (compressed \? .*?)\);')
def require(s, seq):
    if s.count(seq)!=1: raise ValueError('source assumption drifted: '+seq)
def run(a):
    destination=a.emit_fc8
    if destination:
        dest=destination.resolve()
        if (dest.exists() or destination.is_symlink() or
            any(dest.is_relative_to(p.resolve()) for p in (ROOT,a.graphics101,a.graphics110,a.system110,a.fc))):
            raise ValueError('provide a new output outside all source trees')
    with tempfile.TemporaryDirectory(prefix='fc-format-stage-',dir=dest.parent if destination else None) as temp:
        root=Path(temp)/'producer';root.mkdir()
        report=exercise(a,root)
        if destination:
            (root/'fc-surface-pair.json').write_text(json.dumps(report,sort_keys=True,indent=2)+'\n')
            if dest.exists() or dest.is_symlink():raise ValueError('output appeared during build')
            root.rename(dest)
    print(json.dumps(report,indent=2))
    return 3 if a.require_compatible and not destination else 0

def exercise(a, staged):
    for p,sha in zip((a.graphics101,a.graphics110,a.system110),PIN):check(p,sha)
    fc=a.fc.resolve(); out=fc/'dp/drivers/soc/dp/Sm8750DpOut.cpp'
    files={'fc-panel':fc/'panel/DpuFlip.h','fc-dp':out,'dma':ROOT/'y700_turnipmetal/Dma.inc','fc-image':ROOT/'y700_turnipmetal/Image.inc',
           'fc-surface':fc/'color/SurfacePixels.h','fc-layout':fc/'color/Layout.h','fc-link':fc/'dp/drivers/soc/dp/DpExternalModes.h',
           'fc-reg':fc/'panel/DpuUbwc.h','system-panel':a.system110/'drivers/soc/display/Sm8750Dpu/DpuFlip.h',
           'system-reg':a.system110/'drivers/soc/display/Sm8750Dpu/DpuUbwc.h','graphics101':a.graphics101/'driver/Texture.mm',
           'graphics110':a.graphics110/'driver/Texture.mm','surface110':a.graphics110/'SurfacePixels.h'}
    meta={}
    if a.emit_fc8:
        from materialize import prepare
        meta=prepare(a.graphics110,staged)
        files['selected-producer']=staged/'driver/Texture.mm'
    data={k:p.read_bytes() for k,p in files.items()}
    digests={k:hashlib.sha256(b).hexdigest() for k,b in data.items()}
    for k,expected in FC_INPUTS.items():
        if digests[k]!=expected:raise ValueError('unreviewed FC source: '+k)
    src={k:b.decode() for k,b in data.items()}
    require(src['fc-dp'],'#include "Dma.inc"')
    require(src['fc-image'],'if (!lossless && type) return {};')
    require(src['fc-link'],'format != DpPixelFormat::Rgb8 ||')
    for k in ('graphics101','graphics110'):
        require(src[k],'isOwnFormat(format, ref)')
    # surfacePixels itself, not the comments or file size. If the storage
    # calculation diverges, the existing tests cannot decide channel depth.
    if fn(src['fc-surface'],'static constexpr SurfacePixels surfacePixels') != fn(src['surface110'],'static constexpr SurfacePixels surfacePixels'):
        raise ValueError('plane storage calculation changed independently of sample encoding')
    require(src['graphics110'],'VK_FORMAT_A2B10G10R10_UNORM_PACK32;')
    require(src['graphics110'],'const bool compressed = pixels.flagsBytesPerRow, tenBit = compressed && isTenBit(shape.pixelFormat, ref);')
    require(src['graphics110'],'const VkFormat format = coded ? coded->format : tenBit ? tenBitFormat : info.format;')
    require(src['graphics101'],'const VkFormat format = coded ? coded->format : info.format;')
    require(src['dma'],'mmioRd(dma+kSrcFormat) != format')
    cpp=(HERE/'replay.cpp').read_text()
    pieces={'OLD_OWN':fn(src['graphics101'],'bool isOwnFormat('),'NEW_OWN':fn(src['graphics110'],'bool isOwnFormat('),
        'NEW_TEN':fn(src['graphics110'],'bool isTenBit('),'PANEL_FC':pexpr(src['fc-panel']),
        'PANEL_UP':pexpr(src['system-panel']),'DX':expr(src['system-reg'],'kFormatTenBit'),
        'BGRA':expr(src['fc-dp'],'kFormatBgra'),'PACKED':expr(src['fc-dp'],'kFormat565'),
        'FRAME_DEF':match(src['fc-reg'],r'(constexpr uint32_t kFormatFrameMask[^;]+;)'),
        'STAGE_PIPE':fn(src['dma'],'void stagePipe('),
        'READBACK':match(src['dma'],r'const uint32_t format = (gScan\.nextTiled \?[^;]+);')}
    producer=src.get('selected-producer',src['graphics101'])
    require(producer,'const VkFormat format = coded ? coded->format : info.format;')
    require(producer,'isOwnFormat(format, ref)')
    pieces['SELECT_OWN']=fn(producer,'bool isOwnFormat(')
    for key,v in pieces.items():cpp=cpp.replace('/*'+key+'*/',v)
    with tempfile.TemporaryDirectory(prefix='fc-surface-') as d:
        d=Path(d); (d/'gate.cpp').write_text(cpp)
        (d/'SurfacePixels.h').write_bytes(data['fc-surface']); (d/'Layout.h').write_bytes(data['fc-layout'])
        command=[os.environ.get('CXX','c++'),'-std=c++17','-O1','-Wall','-Wextra','-Werror','-Wno-multichar','-fsanitize=address,undefined','-fno-sanitize-recover=all']
        if sys.platform.startswith('linux'):command+=['-fno-pie','-no-pie']
        subprocess.run([*command,str(d/'gate.cpp'),'-o',str(d/'gate')],check=True)
        result=json.loads(subprocess.check_output([str(d/'gate')],text=True))
        if a.emit_fc8:
            # Retest retained TM100 board changes against this 1.1-derived tree,
            # not the historical tree. GCC's ASan PIE can collide with Linux ASLR.
            import shlex
            wrapper=d/'host-cxx'
            wrapper.write_text('#!/bin/sh\nexec '+shlex.quote(os.environ.get('CXX','c++'))+
                    (' -fno-pie -no-pie' if sys.platform.startswith('linux') else '')+' "$@"\n')
            wrapper.chmod(0o700)
            existing=HERE.parents[1]/'v100'
            code="import sys;from pathlib import Path;sys.path.insert(0,sys.argv[1]);import metal4;metal4.exercise(Path(sys.argv[2]),Path(sys.argv[3]),sys.argv[4])"
            logs=subprocess.check_output([sys.executable,'-B','-c',code,str(existing),str(staged),str(d),str(wrapper)],text=True)
            subprocess.run([wrapper,'-std=c++20','-O1','-Wall','-Wextra','-Werror','-pthread','-fsanitize=address,undefined',
                            '-fno-sanitize-recover=all',staged/'tests/memoryless_pool.cpp','-o',d/'pool'],check=True)
            logs+=subprocess.check_output([d/'pool'],text=True)
            result['retained_fc_host_gates']=logs.splitlines()
            result['retained_fc_memoryless_pool']='passed'
    result.update(status='MATCHED_FC8_SOURCE_PAIR' if a.emit_fc8 else 'BLOCKED_10BIT_SOURCE_PAIR',pinned_commits=list(PIN),
        sha256=digests, fallback=meta,
        excluded=['target linkage','GPU execution','actual screen output','DP 10-bpc transport','HDR','async present completion'])
    if a.emit_fc8:
        result['files']={p.relative_to(staged).as_posix():hashlib.sha256(p.read_bytes()).hexdigest()
                         for p in sorted(staged.rglob('*')) if p.is_file()}
    return result
if __name__=='__main__':
    p=argparse.ArgumentParser(description=__doc__)
    for arg in ('graphics101','graphics110','system110','fc'):p.add_argument('--'+arg,type=Path,required=True)
    p.add_argument('--emit-fc8',type=Path,help='emit matched pre-10-bit/async userspace source cohort, no target binaries')
    p.add_argument('--require-compatible',action='store_true',help='return 3 for a demonstrated incompatible pair; inspection mode returns 0 after the probe')
    sys.exit(run(p.parse_args()))
