# SPDX-License-Identifier: LicenseRef-MITNC-1.0
"""Compile the generated streaming path with RAM-backed MMIO and a mock DPU."""
from pathlib import Path
import os
import subprocess
import sys

if len(sys.argv) not in (2, 3) or (len(sys.argv) == 3 and sys.argv[2] != '--turnip'):
    raise SystemExit('usage: test_wide.py OUT [--turnip]')
turnip = len(sys.argv) == 3
out = Path(sys.argv[1]).resolve()
dp = out / 'drivers/soc/dp'
# The I fixture runs inside PowerKit too. Its UHD storage format implies
# two pixels per clock only in I, independent of the parent environment.
here = Path(__file__).resolve().parent
source = here.parent / 'y700_turnipmetal' if turnip else here
for staged, alternate in ((dp.parent / 'display/NativeGopDisplay/DpExt.h', 'DpExtTm03.h'),
                          (dp / 'SplitPlan.h', 'SplitPlanTm03.h'),
                          (dp / 'Y700Dp.h', 'DpOutputPolicyTm03.h')):
    if staged.read_bytes() != (source / (alternate if turnip else staged.name)).read_bytes():
        raise ValueError('DP timing fixture does not match ' + staged.name)

drivers = Path(__file__).resolve().parent.parent / 'y700-macos/drivers'
cpp = (dp / 'Sm8750DpBridge.cpp').read_text()
head = (dp / 'Sm8750DpBridge.h').read_text()
constants = cpp[cpp.index('constexpr uint32_t kLinkMainlinkEnable'):cpp.index('constexpr uint32_t kPhyTxLaneCtl01')]
mnd = head[head.index('    struct Mnd {'):head.index('    bool openWindows(')]
start = cpp.index('namespace {\ninline uint64_t q32Div')
stream = cpp[start:cpp.index('\n}', cpp.index('bool DpBridge::startTpgStream(', start)) + 2]
test = r'''
#include <cassert>
#include <cstdio>
#include <cstring>
#include <Y700Dp.h>
#include <Sm8750DpHw.h>
using namespace sm8750dp;
using namespace erhaidpext;
extern "C" int y700_dp_current(void) { return 1; }

namespace sm8750dpout {
bool on;
DpExternalTiming last;
void stop() { on=false; }
bool active() { return on; }
bool start(const DpExternalTiming &t) { assert(!on); last=t; return on=true; }
}
''' + constants + '''
struct DpBridge {
''' + mnd + r'''
    Mnd solvePixelMnd(uint32_t,uint32_t);
    uint32_t calcTu(uint32_t,uint32_t,uint32_t,uint32_t,uint32_t*,uint32_t*);
    bool startTpgStream(const DpLink &,const DpExternalTiming &);
    bool fPhyConfigured=true,fMapped=true,fPixelClockOn=false,fStreamOn=false,fLinkUp=false;
    bool badM=false,badBus=false,clock=true,video=true;
    unsigned fQmpRateKhz=810000,fQmpVcoDivKhz=1350000,fRefresh=0,fWidth=0,fHeight=0;
    uint32_t fDispCc[kHwDispCcBytes/4]{},fDp[0x3000/4]{};
    char fLastError[64]{},fStage[64]{};
    unsigned enableMode(){return 3;}
    bool sameConnection(){return true;}
    void live(const char*){}
    void note(const char*,...){}
    void ackPendingIntr1(){}
    void ackPendingIntr2(){}
    bool waitIntr2Ack(unsigned,unsigned){return video;}
    bool waitBits(uint32_t*,unsigned,unsigned,unsigned,unsigned,unsigned){return true;}
    bool branchOn(uint32_t*,unsigned){return clock;}
    uint32_t &reg(uint32_t *base,unsigned off){
        assert(!(off&3u));
        assert(base==fDp ? off<sizeof fDp : off<sizeof fDispCc);
        assert(base!=fDp || off<kHwDpP0 || fPixelClockOn);
        return base[off/4];
    }
    uint32_t rd(uint32_t *base,unsigned off){return reg(base,off);}
    void wr(uint32_t *base,unsigned off,unsigned val){
        if (badM && base==fDispCc && off==kCcDpPixel0Rcg+kRcgM) val^=1;
        if (badBus && base==fDp && off==kHwDpP0+kP0IntfConfig) val^=16;
        reg(base,off)=val;
    }
};
''' + stream + r'''
constexpr DpLink hbr3{kDpHbr3Khz,4};
static DpExternalTiming mode(DpTiming t){
    EdidInfo e{};
    e.modes[e.modeCount++]={t,0,true};
    auto modes=buildDpExternalModes(e,hbr3,DpPixelFormat::Rgb8);
    assert(modes.count==1);
    return modes.modes[0];
}
static void verify(DpBridge &b,DpTiming t,unsigned bus,unsigned m,unsigned n,
                   unsigned mvid,unsigned valid,unsigned tu,unsigned delay){
    const auto ext=mode(t);
    const auto wire=y700dp::entry(ext,1000);
    const auto ticks=busTiming(wire);
    const unsigned ppc=t.pixelKhz/bus;
    assert(ppc*bus==t.pixelKhz && (ppc==2)==wideBus(wire));
    assert(ticks.pixelHz==bus*1000 && ticks.width*ppc==t.hActive);
    assert(ticks.hsync*ppc==t.hSyncWidth && ticks.height==t.vActive);
    assert((ticks.hfp+ticks.hbp+ticks.hsync)*ppc==t.hBlank);
    assert(ticks.vfp+ticks.vbp+ticks.vsync==t.vBlank);
    if (ppc==2) assert(!ticks.hfp && !ticks.vfp);
    assert(b.startTpgStream(hbr3,ext) && sm8750dpout::last==ext);
    auto link=[&](unsigned off){return b.rd(b.fDp,kHwDpLink+off);};
    auto rcg=[&](unsigned off){return b.rd(b.fDispCc,kCcDpPixel0Rcg+off)&0xffffu;};
    assert((rcg(kRcgCfg)&0x371e)==0x2200 && rcg(kRcgM)==m);
    assert(rcg(kRcgN)==(~(n-m)&0xffff) && rcg(kRcgD)==(~n&0xffff));
    assert(link(kHwLinkMvid)==mvid && link(kHwLinkNvid)==0x8000);
    assert(link(kLinkActiveHorVer)==(uint32_t(t.vActive)<<16 | t.hActive));
    assert(link(kLinkTotalHorVer)==(uint32_t(t.vActive+t.vBlank)<<16 | uint32_t(t.hActive+t.hBlank)));
    assert(link(kHwLinkValidBoundary)==(delay<<16 | valid) && link(kLinkTu)+1==tu);
    assert(b.rd(b.fDp,kHwDpP0+kP0IntfConfig)==(ppc==2?0x15:0x05));
    assert(link(kLinkStateCtrl)==kLinkStateSendVideo);
}
int main(){
    constexpr DpTiming q200{805660,2560,160,48,32,1440,41,3,5,true,false};
    constexpr DpTiming q240{972680,2560,160,48,32,1440,50,3,5,true,false};
    constexpr DpTiming q144{580080,2560,160,48,32,1440,41,3,5,true,false};
    auto hd=edid_detail::vicTiming(16);
    DpBridge b;
    b.fDp[(kHwDpP0+kP0IntfConfig)/4]=5;
    verify(b,hd,148500,11,100,6007,8,58,111);
    verify(b,q200,402830,7444,24947,32592,47,63,21);
    verify(b,q240,486340,23001,63847,39349,55,61,13);
    verify(b,q144,580080,2417,5625,23467,21,39,34);
    verify(b,edid_detail::vicTiming(93),148500,11,100,12015,11,40,40);
    verify(b,edid_detail::vicTiming(97),297000,11,50,24030,22,40,24);
    verify(b,hd,148500,11,100,6007,8,58,111);

    auto ext=mode(q240);
    DpBridge f;
    f.clock=false;
    assert(!f.startTpgStream(hbr3,ext) && !f.fPixelClockOn);
    f.clock=true;
    assert(!f.startTpgStream({810000,2},ext) && !f.fPixelClockOn);
    auto bad=q200;
    bad.hSyncWidth++;
    assert(!f.startTpgStream(hbr3,mode(bad)));
    bad=q200; bad.hBlank++;
    assert(!f.startTpgStream(hbr3,mode(bad)));
    bad=q200; bad.pixelKhz++;
    assert(!f.startTpgStream(hbr3,mode(bad)));
    bad=q200; bad.hBlank=16; bad.hSyncOffset=2; bad.hSyncWidth=8;
    assert(!f.startTpgStream(hbr3,mode(bad)) && !strcmp(f.fLastError,"wide-tu-budget"));
    f.fDispCc[(kCcDpPixel0Rcg+kRcgCfg)/4]=3;
    assert(!f.startTpgStream(hbr3,ext) && !strcmp(f.fLastError,"wide-rcg-divider"));
    f.fDispCc[(kCcDpPixel0Rcg+kRcgCfg)/4]=1;
    f.badM=true;
    assert(!f.startTpgStream(hbr3,ext) && !strcmp(f.fLastError,"wide-rcg-readback"));
    f.badM=false; f.badBus=true;
    assert(!f.startTpgStream(hbr3,ext) && !strcmp(f.fLastError,"p0-bus-readback"));
    assert(!sm8750dpout::active());
    f.badBus=false; f.video=false;
    assert(!f.startTpgStream(hbr3,ext));
    assert(f.startTpgStream(hbr3,mode(hd)) && !f.rd(f.fDp,kHwDpP0+kP0IntfConfig));
    puts("Y700 DP bridge: full MSA/TU, pixel0 MND, P0 1/2ppc, fallback and fault injection passed");
}
'''
if turnip:
    old = '''    verify(b,edid_detail::vicTiming(93),148500,11,100,12015,11,40,40);
    verify(b,edid_detail::vicTiming(97),297000,11,50,24030,22,40,24);
'''
    new = '''    constexpr DpTiming uhd60{594000,3840,560,176,88,2160,90,8,10,true,true};
    constexpr DpTiming uhd30{297000,3840,560,176,88,2160,90,8,10,true,true};
    verify(b,uhd30,297000,11,50,12015,11,40,40);
    verify(b,uhd60,594000,11,25,24030,22,40,24);
'''
    assert test.count(old) == 1
    test = test.replace(old, new, 1)
source = out / 'wide.cpp'
source.write_text(test)
subprocess.run([*([os.environ['Y700_HOST_CXX']] if 'Y700_HOST_CXX' in os.environ else ['xcrun','clang++']), '-std=c++20', '-Wall', '-Wextra', '-Werror', '-O1',
                '-fsanitize=address,undefined', '-fno-sanitize-recover=all',
                '-I', dp, '-I', dp.parent / 'display/NativeGopDisplay',
                '-I', drivers / 'common/include', '-I', drivers / 'soc/usb/Sm8750Dwc3',
                source, '-o', out / 'wide'], check=True)
subprocess.run([out / 'wide'], check=True)
