# SPDX-License-Identifier: LicenseRef-MITNC-1.0
"""Host-only typed compressed-surface experiment; FC8 is unchanged."""
import argparse
import hashlib
import json
import os
from pathlib import Path
import re
import shutil
import subprocess as sp
import sys
import tempfile

HERE=Path(__file__).resolve().parent
ROOT=HERE.parents[2]
OLD='20f51840c8c2849e208c6e60def9065c5ec51d14'
NEW='39d81f482b9b9487c342f113470ca6cd59a47a90'
SYSTEM='7e6ee045c7da64aacc8f24fb7ec8e6a7ea2e34e0'
HEADER='''// Host-only extracted source; not a target translation unit.
#if !defined(Y700_FORMAT_HOST_REPLAY) || defined(KERNEL) || defined(__KERNEL__)
#error "FC10 host-only experiment"
#endif
'''
def check(repo,pin):
    def git(*a):return sp.check_output(['git','--no-replace-objects','-C',repo,*a],text=True).strip()
    if git('rev-parse','HEAD')!=pin or git('status','--porcelain'):raise ValueError('wrong or dirty source '+pin)
def digest(data):return hashlib.sha256(data).hexdigest()
def one(s,a,b):
    if s.count(a)!=1:raise ValueError('unexpected source site: '+a[:60])
    return s.replace(a,b)
def find(s,p):
    m=re.findall(p,s,re.S)
    if len(m)!=1:raise ValueError('wrong source shape: '+p[:90])
    return m[0]
def body(s,signature,indent=''):
    return find(s,'('+re.escape(signature)+r'[^;{}]*\{.*?\n'+indent+r'\})')
def extract(a,out):
    for p,h in [(a.old,OLD),(a.new,NEW),(a.system,SYSTEM)]:check(p,h)
    # The source-level experiment is constrained to the exact inspected
    # producer/consumer contracts, not any arbitrary output tree.
    fc=a.fc
    fixed={
      'DpuFlip.h':(fc/'panel/DpuFlip.h','7206d43ed48dea7b106fb869cec9fecc818cfb59db724213b329e66fcd0e0e5a'),
      'PanelLatch.inc':(ROOT/'y700_turnipmetal/PanelLatch.inc','f2086c3b311bce5a485f0da7e2148f35b5967a984df5f21186bba60fca2237a2'),
      'Dma.inc':(ROOT/'y700_turnipmetal/Dma.inc','b1e230958fdbeb4070d1e2dbd4e227fd1f6560ba21b9719f68eb0774c70c46a4'),
      'Layout.h':(ROOT/'y700_turnipmetal/Layout.h','970b68fcb8c86a75b3e227b53f0e133c470bea86d964b283faaebc5a78e0be98'),
      'Image.inc':(ROOT/'y700_turnipmetal/Image.inc','ec9a2920518636fb83e0da6a0519660b716c6d7aa6651e8220fcf2c7d0d6f7a5'),
      'DpFrame.h':(ROOT/'y700_turnipmetal/DpFrame.h','73a77aeb9d39c30235048d8f7d7c393183e1ab3ee261d22e63777d65da8707d0'),
      'GpuFrame.h':(fc/'dp/GpuFrame.h','f7ad41346676fecd0db940766aae12c7179f14451e32b791615ab3ae459c7e97'),
      'SurfacePixels.h':(fc/'dp/SurfacePixels.h','5c26b46faf4d4eeaa64c8fe8e3e30971a2ac5223f2a957801bfb8cce5ca73680')}
    src={}
    sources={}
    for k,(p,h) in fixed.items():
        b=p.read_bytes()
        if digest(b)!=h:raise ValueError('unreviewed FC input '+k)
        src[k]=b.decode();sources[k]=h
    for k,p in [('texture101',a.old/'driver/Texture.mm'),('texture110',a.new/'driver/Texture.mm'),
                ('bytes110',a.new/'driver/Texture+Bytes.mm'),
                ('sysPanel',a.system/'drivers/soc/display/Sm8750Dpu/DpuFlip.h'),
                ('sysUbwc',a.system/'drivers/soc/display/Sm8750Dpu/DpuUbwc.h'),
                ('surface110',a.new/'SurfacePixels.h')]:
        b=p.read_bytes();src[k]=b.decode(); sources[k]=digest(b)
    b=src['DpuFlip.h'];l=src['PanelLatch.inc'];d=src['Dma.inc']
    # Both generations have identical storage mathematics; no surface
    # metadata inspected by the existing display says what its samples mean.
    if body(src['SurfacePixels.h'],'static constexpr SurfacePixels surfacePixels')!=body(src['surface110'],'static constexpr SurfacePixels surfacePixels'):
        raise ValueError('changed storage geometry')
    # Record actual target/prog/compare method and same-target transition.
    target=find(b,r'(struct Target \{.*?\n\};)')
    target=one(target,'  uint32_t flags = 0, flagsStride = 0;', '  Depth samples=Depth::rows8;\n  uint32_t flags = 0, flagsStride = 0;')
    funcs='\n'.join(body(b,s) for s in ('constexpr uint32_t rectAddress(','inline bool isScaled(','inline bool sameScale(','inline bool sameTarget('))
    prog=body(b,'  void programBase(', '  ')
    match=body(l,'  bool baseMatches(', '  ')
    condition=find(b,r'\(scalePending \|\| current\.flagsStride != baseNext->flagsStride\)')
    # Host-only implementation of explicit depth. This is NOT a target ABI
    # change: the new Target field is fed only by admitted test fixtures.
    oldpanel=target+'\n'+funcs+'\n'
    newpanel=target+'\n'+one(funcs,'return a.base == b.base &&','return a.samples == b.samples && a.base == b.base &&')+'\n'
    aexpr='compressed ? (ps.format[0] & ~(clear | ubwc::kFormatFrameMask)) | ubwc::kFormatFrameUbwc : ps.format[0] & ~clear'
    nexpr='experiment::word(ps.format[0] & ~clear, t.samples, ubwc::kFormatFrameMask, ubwc::kFormatFrameUbwc, ubwc::kFormatTenBit)'
    pnew=one(prog,aexpr,nexpr)
    # Compare format at each pipe even on same-size 8/10 transitions.
    mnew=one(match,'const bool layout = geometry || compressed != bool(current.flagsStride) || t.surface != current.surface;',
        'const bool layout = geometry || compressed != bool(current.flagsStride) || t.surface != current.surface || t.samples != current.samples;')
    mnew=one(mnew,'      if (!layout) continue;\n      const uint32_t format = p.format[0] & ~(t.surface && path.alpha ? kFormatAlphaEnable : 0u);',
        '''      const uint32_t format = p.format[0] & ~(t.surface && path.alpha ? kFormatAlphaEnable : 0u);
      if (hw.rd(b + kSrcFormat) != experiment::word(format,t.samples,ubwc::kFormatFrameMask,ubwc::kFormatFrameUbwc,ubwc::kFormatTenBit)) return false;
      if (!layout) continue;''')
    mnew=one(mnew,'          hw.rd(b + kSrcFormat) != (compressed ? (format & ~ubwc::kFormatFrameMask) | ubwc::kFormatFrameUbwc : format) ||\n','')
    conditionnew=one(condition,'scalePending || ','scalePending || current.samples != baseNext->samples || ')
    # DP stagePipe is THE FC function; pending poll/replay retains depth as
    # well as frame token & layout. No actual Present wire struct is emitted.
    pipe=body(d,'void stagePipe(')
    pipenew=one(pipe,'const y700frame::Image &image)', 'const y700frame::Image &image, Depth samples)')
    pipenew=one(pipenew,'(kFormatBgra & ~ub::kFormatFrameMask) | ub::kFormatFrameUbwc',
                  'experiment::word(kFormatBgra,samples,ub::kFormatFrameMask,ub::kFormatFrameUbwc,ub::kFormatTenBit)')
    expected=find(d,r'const uint32_t format = (gScan\.nextTiled \?[^;]+);')
    expectednew=one(expected,'kFormatBgra | ub::kFormatFrameUbwc','experiment::word(kFormatBgra,gScan.nextSamples,ub::kFormatFrameMask,ub::kFormatFrameUbwc,ub::kFormatTenBit)')
    unpack=find(d,r'const uint32_t unpack = (gScan\.nextTiled \?[^;]+);')
    comparisons=find(d,r'(if \(mmioRd\(dma\+kSrc0Addr\).*?mmioRd\(dma\+kSrcXy\) != i\*gTiming\.laneWidth\(\)\) return false;)')
    def readback(fmt):
        return ('\nbool sourceRegistersMatch(){const auto image=gScan.nextTiled?y700frame::native(gTiming.width,gTiming.height):y700frame::Image{};'
            'const uint32_t format='+fmt+';const uint32_t unpack='+unpack+';'
            'for(unsigned i=0;i<2;++i){uint32_t dma=i?0x200u:0x100u;'+comparisons+'}return true;}')
    poll=find(d,r'if \(r\.poll\) return ([^;]+);')
    pollnew=poll+' && gScan.nextSamples == r.samples && gScan.identity == r.identity'
    stage=find(d,r'(gScan\.pending = addr;\s+gScan\.nextTiled = r\.tiled;)')
    latch=find(d,r'(gScan\.tiled = gScan\.nextTiled;)')
    oldstate=stage+'\n';newstate=stage+'\ngScan.nextSamples=r.samples;\ngScan.identity=r.identity;'
    newlatch=latch+'\ngScan.samples = gScan.nextSamples;'
    chunks={
      'target-old.inc':oldpanel,'target-new.inc':newpanel,
      'panel-old.inc':prog+'\n'+match+'\n bool needsMatch(const Target *baseNext) {return '+condition+';}',
      'panel-new.inc':pnew+'\n'+mnew+'\n bool needsMatch(const Target *baseNext) {return '+conditionnew+';}',
      'dma-old.inc':pipe+'\nuint32_t expected(){return '+expected+';}\nbool poll(const Request &r,uint32_t token,bool high){return '+poll+';}\nvoid staged(uint32_t addr,const Request&r){'+oldstate+'}\nvoid latched(){'+latch+';}' + readback(expected),
      'dma-new.inc':pipenew+'\nuint32_t expected(){return '+expectednew+';}\nbool poll(const Request &r,uint32_t token,bool high){return '+pollnew+';}\nvoid staged(uint32_t addr,const Request&r){'+newstate+'}\nvoid latched(){'+newlatch+';}' + readback(expectednew),
      'producer.inc':'namespace old {'+body(src['texture101'],'bool isOwnFormat(')+'}\nnamespace newer {constexpr VkFormat tenBitFormat = VK_FORMAT_A2B10G10R10_UNORM_PACK32;\n'+body(src['texture110'],'bool isTenBit(')+'\n'+body(src['texture110'],'bool isOwnFormat(')+'\n'+body(src['bytes110'],'uint32_t eightBit(')+'\n'+body(src['bytes110'],'uint32_t tenBit(')+'}\n',
    }
    # Retain the exact region/stride iteration and CPU conversion lambdas;
    # the ObjC move is represented by the fixture's immutable texel vector.
    each=find(src['bytes110'],r'(const auto forEach = \[&\]\(auto &&convert\).*?\n        \};)')
    upload=find(src['bytes110'],r'(if \(toTexture\) forEach\([^\n]*texel = tenBit\(texel\); \}\);)')
    download=find(src['bytes110'],r'(if \(!toTexture\) forEach\([^\n]*texel = eightBit\(texel\)[^\n]*\}\);)')
    chunks['rows.inc']='namespace newer {\nvoid copyRows(char *bytes,size_t bytesPerRow,size_t width,size_t rows,bool toTexture,std::vector<uint32_t>&texels){struct {struct{size_t width;}size;}region{{width}};'+each+'\n'+upload+'\n'+download+'\n} }'
    # The official 10-bit decode bit is not guessed from register dumps.
    dx=find(src['sysUbwc'],r'constexpr uint32_t kFormatTenBit\s*=\s*([^;]+);')
    if 'ubwc::kFormatTenBit' not in src['sysPanel']:raise ValueError('missing official paired change')
    chunks['dx.inc']='constexpr uint32_t kFormatTenBit='+dx+';'
    for k,s in chunks.items():(out/k).write_text(HEADER+s+'\n')
    shutil.copyfile(HERE/'Contract.h',out/'Contract.h')
    # These headers are data-layout arithmetic only and retain their notices.
    for name in ('SurfacePixels.h','Layout.h'):
        (out/name).write_text(src[name])
    shutil.copyfile(a.new/'LICENSE',out/'LICENSE-TurnipMetal')
    shutil.copyfile(a.system/'LICENSE',out/'LICENSE-OnePlus')
    for name,p in [('TurnipMetal',a.new),('OnePlus',a.system),('FC',ROOT)]:
        shutil.copytree(p/'LICENSES',out/('LICENSES-'+name))
        if name!='FC':shutil.copyfile(p/'NOTICE',out/('NOTICE-'+name))
    shutil.copyfile(ROOT/'LICENSE',out/'LICENSE-FC')
    shutil.copyfile(ROOT/'NOTICE',out/'NOTICE-FC')
    return sources

def run(a):
    dest=a.out.resolve()
    if dest.exists() or a.out.is_symlink() or any(dest.is_relative_to(x.resolve()) for x in (a.old,a.new,a.system,a.fc,ROOT)):
        raise ValueError('output must be new, outside input checkouts')
    with tempfile.TemporaryDirectory(prefix='fc10-host-',dir=dest.parent) as tmp:
        tmp=Path(tmp);out=tmp/'stage';out.mkdir()
        source=extract(a,out)
        cxx=[os.environ.get('CXX','c++'),'-std=c++20','-O2','-Wall','-Wextra','-Werror','-Wno-multichar','-fsanitize=address,undefined','-fno-sanitize-recover=all']
        if sys.platform.startswith('linux'):cxx+=['-fno-pie','-no-pie']
        sp.run([*cxx,'-DY700_FORMAT_HOST_REPLAY=1','-I',out,HERE/'replay.cpp','-o',tmp/'replay'],check=True)
        result=json.loads(sp.check_output([tmp/'replay'],text=True))
        guard=tmp/'blocked.cpp';guard.write_text('#include "Contract.h"\n')
        for flags in ([],['-DY700_FORMAT_HOST_REPLAY=1','-DKERNEL=1']):
            rejected=sp.run([cxx[0],'-std=c++20','-I',out,*flags,'-fsyntax-only',guard],capture_output=True,text=True)
            if rejected.returncode==0 or 'FC10 experiment' not in rejected.stderr:
                raise ValueError('host-only boundary missing')
        result['host_only_compile_guards_rejected']=2
        if a.require_target:
            # No public runtime metadata path supplies the type. Never
            # publish an opt-in target-capability receipt from a fixture.
            result['status']='BLOCKED_TARGET_NO_PER_SURFACE_ENCODING_AUTHORITY'
            print(json.dumps(result,indent=2));return 3
        report={'status':'HOST_ONLY_TYPES_MATCH_BUT_TARGET_BLOCKED','host_only':True,'target_linked':False,
                'real_surface_provenance':False,'hardware_tested':False,'default':'FC8 unchanged',
                'reference':[OLD,NEW,SYSTEM],'reviewed_input_sha256':source,
                **result,'files':{p.relative_to(out).as_posix():digest(p.read_bytes()) for p in sorted(out.rglob('*')) if p.is_file()}}
        (out/'format10-report.json').write_text(json.dumps(report,indent=2,sort_keys=True)+'\n')
        if dest.exists() or dest.is_symlink():raise ValueError('output appeared')
        out.rename(dest)
    print(json.dumps({k:v for k,v in report.items() if k not in ('files','reviewed_input_sha256')},indent=2))
    return 0
if __name__=='__main__':
    parser=argparse.ArgumentParser(description=__doc__)
    for name in ('old','new','system','fc','out'):parser.add_argument('--'+name,type=Path,required=True)
    parser.add_argument('--require-target',action='store_true',help='always refuses absent real per-surface encoding evidence')
    sys.exit(run(parser.parse_args()))
