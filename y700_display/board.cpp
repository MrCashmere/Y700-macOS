// SPDX-License-Identifier: BSD-2-Clause-Patent
// Boot-path check for TB322FU. Keep the existing copy path on an unfamiliar
// bootloader layout. No DSI programming, panel power transitions or mode sets.
#include "DpuSurvey.h"
using namespace sm8750dpu;
static_assert(kPanelWidth == 1904 && kPanelHeight == 3040 && kSplashStride == 7616);
static_assert(kSplash == 0xfc800000 && kSplashBytes == 0x2b00000);
static_assert(__builtin_offsetof(Survey, ctls[0].layerActive) == 0x4fc);
static_assert(__builtin_offsetof(Survey, lms[0].src[6]) == 0x724);
static bool supported(const Survey &s) {
    const auto &c=s.ctls[0];
    if(!s.clocks.readable || (c.top & (1<<17)) || c.intfActive!=6 ||
       c.fetchActive!=0x30000 || c.pipeActive!=0x30000 || c.layerActive!=3) return false;
    constexpr uint32_t half=kPanelWidth/2, extent=kPanelHeight<<16|half;
    for(unsigned i=0;i!=2;i++){
        const auto &p=s.pipes[i];
        const auto &l=s.lms[i];
        if(p.addr[0]!=kSplash || p.srcSize!=extent || p.outSize!=extent ||
           p.srcXy!=i*half || p.outXy!=i*half || p.ystride[0]!=kSplashStride ||
           p.format!=0x237ff || p.unpack!=0x03020001 || (p.multirect&1) ||
           l.outSize!=extent || l.src[5]!=0x4140 || l.src[6]!=0xc0c0 ||
           !(s.intfs[i+1].en&1))return false;
    }
    return true;
}
#ifndef HOST_TEST
class IOService;
extern "C" void IOLog(const char*,...);
namespace sm8750dpu {void flipRun(IOService*,const Survey&,const SmmuSurvey&,uint32_t);}
extern "C" void y700_enable_flip(IOService *owner,const Survey &s,const SmmuSurvey &m,uint32_t level){
    bool ok=supported(s);
    IOLog("Y700DPU: layout=%u CTL0 pipes=%x LMs=%x left=%x right=%x stride=%u intf=%x/%x\n",
          ok,s.ctls[0].pipeActive,s.ctls[0].layerActive,s.pipes[0].srcSize,s.pipes[1].srcSize,
          s.pipes[0].ystride[0],s.intfs[1].en,s.intfs[2].en);
    if(ok)sm8750dpu::flipRun(owner,s,m,level);
}
#else
#include <cassert>
#include <cstdio>
int main(){
    Survey s{};
    auto &c=s.ctls[0];
    c.top=0xf0000000;c.intfActive=6;c.fetchActive=c.pipeActive=0x30000;c.layerActive=3;
    s.clocks.readable=true;
    for(unsigned i=0;i<2;i++){
        auto &p=s.pipes[i];
        p.addr[0]=0xfc800000; p.ystride[0]=7616;p.srcSize=p.outSize=0x0be003b8;
        p.srcXy=p.outXy=i*952; p.format=0x237ff; p.unpack=0x03020001;
        s.lms[i].outSize=p.outSize; s.lms[i].src[5]=0x4140; s.lms[i].src[6]=0xc0c0;
        s.intfs[i+1].en=1;
    }
    assert(supported(s));
    auto path=viewPath(s);
    assert(path.dualDsi && path.flippable && path.stagedOk && path.splashPipes==3);
    assert(flipFlushMask(path.splashPipes)==3);
    c.layerActive=15;assert(!supported(s));c.layerActive=3;
    s.pipes[0].ystride[0]=13568;assert(!supported(s));s.pipes[0].ystride[0]=7616;
    s.pipes[1].srcXy=848;assert(!supported(s));s.pipes[1].srcXy=952;
    s.pipes[1].addr[0]=0;assert(!supported(s));s.pipes[1].addr[0]=0xfc800000;
    s.lms[1].src[6]=0xc004;assert(!supported(s));
    puts("PASS TB322FU boot layout, two VIG sources, CTL flush mask and refusal cases");
}
#endif
