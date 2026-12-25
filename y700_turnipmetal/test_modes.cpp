// SPDX-License-Identifier: BSD-2-Clause-Patent
// Adapted from miaoyu114514-coder/Y700-macOS 29b27ce, y700_metal/test_modes.cpp.
// TB322FC host model for the staged GOP and Display I3 refresh code.
#include <array>
#include <cassert>
#include <cstdio>
#include <cstring>
#include <map>
#include <string>
#include <vector>
static bool bandwidthReady = true;
extern "C" bool y700_bw_mode(unsigned lines, unsigned hz, bool confirmed) {
    assert((hz == 60 && lines == 6800) || (hz == 120 && lines == 3400) ||
           ((hz == 90 || hz == 165) && lines == 3120));
    return confirmed || bandwidthReady;
}
#define Y700_REFRESH_HOST_TEST 1
#include "gop.cpp"
// Avoid duplicate local constants when both driver files share a test unit.
#define kIOReturnSuccess dpuSuccess
#define kIOReturnBadArgument dpuBadArgument
#define kIOReturnNotReady dpuNotReady
#include "y700_refresh/dpu_refresh.cpp"
#undef kIOReturnSuccess
#undef kIOReturnBadArgument
#undef kIOReturnNotReady
namespace {
using namespace y700refresh;
struct Timing { uint8_t head[16]; uint64_t id; uint32_t score; uint32_t hz; };
std::vector<Timing> modes;
std::map<uintptr_t,uint32_t> regs;
std::map<std::string,uint64_t> props;
int locks, writes, allocated, failAppend=-1;
enum Fault { OK, NoLatch, NoEdge, BrokenRight, MissingInterface, NoService, NoClock, Busy, Blank };
Fault fault;
bool paused = false;
uint32_t rd32(uintptr_t addr){assert(!paused); return regs[addr];}
void wr32(uintptr_t addr,uint32_t val){
    assert(locks==1);
    ++writes;
    regs[addr]=val;
    if (addr==kCtl0Pa+kCtlFlush){
        assert(regs[kCtl0Pa+kCtlIntfFlush]==6 && regs[kCtl0Pa+kCtlPeriphFlush]==6);
        if (fault!=NoLatch) regs[addr]=0;
        if (fault!=NoEdge) ++regs[kIntf1Pa+kIntfFrameCount];
        if (fault==BrokenRight) regs[kDsi1Pa+kDsiTotal]^=1;
    }
}
extern "C" {
void IOLog(const char *, ...){}
void IODelay(unsigned){}
void IOSleep(unsigned){}
void IOLockLock(void *){assert(locks++==0);}
void IOLockUnlock(void *){assert(--locks==0);}
uint64_t mach_absolute_time(){return 450;}
void absolutetime_to_nanoseconds(uint64_t a,uint64_t *p){*p=a*125/3;}
void nanoseconds_to_absolutetime(uint64_t ns,uint64_t *a){*a=ns*3/125;}
void *ioavTimingWithData(const void *buf,uint32_t s,uint32_t f){
    assert(s==2 && f==4);
    uint32_t v[20]={};
    std::memcpy(v,buf,80);
    assert(v[2]==1904 && v[10]==3040 && v[17]==v[1]*v[9]*(v[14]>>16));
    ++allocated;
    return new Timing{{},0,0,v[14]>>16};
}
void ioavTimingSetColorElements(void *,void *){}
bool osArraySetObject(void *,const void *p){
    if (int(modes.size())==failAppend) return false;
    modes.push_back(*static_cast<const Timing *>(p));return true;
}
void osObjectRelease(void *obj){
    for (auto page:{kDispCcGdscPage,kCtl0Pa,kIntf1Pa,kIntf2Pa,kDsi0Pa,kDsi1Pa})
        if(reinterpret_cast<uintptr_t>(obj)==page)return;
    delete static_cast<Timing *>(obj);--allocated;
}
bool ioRegSetPropNum(void *,const char *key,uint64_t val,unsigned bits){
    assert(bits==32);
    props[key]=val;
    return true;
}
void *nativeGopDpuService(void *d,bool){return fault==NoService?nullptr:d;}
IOReturn ioServiceCallPlatformFn(void *,const char *name,bool,void *hz,void *,void *,void *){
    int32_t res=-1;
    assert(y700_dpu_vsync_or_refresh(name,hz,&res));
    return res;
}
bool dpuVsyncFunction(const void *,void *,IOReturn *){return false;}
void *dpuFlipTransactionLock(){return &locks;}
#ifdef Y700_POWERKIT
bool y700_scanout_blocked(){assert(locks==1);return paused;}
#endif
bool osSymbolIsEqualTo(const void *s,const char *name){return std::strcmp(static_cast<const char *>(s),name)==0;}
void *ioDeviceMemoryWithRange(uint64_t p,uint64_t){return reinterpret_cast<void *>(p);}
void *ioMemoryDescriptorMap(void *p,uint32_t){return p;}
uintptr_t ioMemoryMapGetVirtualAddress(void *p){return reinterpret_cast<uintptr_t>(p);}
}
alignas(16) std::array<unsigned char,16384> object;
void *ctx=object.data();
void setup(const HardwareMode &a){
    object.fill(0); props.clear(); modes.clear();regs.clear();fault=OK;writes=0;
    field<uint32_t>(ctx,kOffRefreshHz)=a.hz;
    field<uint64_t>(ctx,kOffVideoWidth)=1904;
    field<uint64_t>(ctx,kOffVideoHeight)=3040;
    assert(y700_setup_timings(nullptr,nullptr,ctx)==a.timingId);
    assert(!allocated && modes.size()==4 && modes[0].hz==a.hz);
    unsigned mask=0;
    for(auto &m:modes){
        auto *spec=findByTimingId(m.id);
        assert(spec && spec->hz==m.hz && spec->score==m.score);
        mask|=1u<<(m.id-1000);
    }
    assert(mask==15);
    regs[kDispCcGdscPage]=0x80000000;
    for(uintptr_t base:{kIntf1Pa,kIntf2Pa}){
        regs[base+kIntfEn]=1;
        regs[base+kIntfVsyncPeriod]=a.intfVsyncPeriod();
        regs[base+kIntfHsyncCtl]=a.intfHsyncCtl();
        regs[base+kIntfLineCount]=500;
    }
    for(uintptr_t base:{kDsi0Pa,kDsi1Pa}){
        regs[base+kDsiCtrl]=1;
        regs[base+kDsiTotal]=a.dsiTotal();
    }
    assert(!y700_set_digital_out_mode(ctx,100,a.timingId));
    assert(props["Y700ActiveRefreshHz"]==a.hz);
}
void expectMode(const HardwareMode &a){
    assert(locks==0 && field<uint32_t>(ctx,kOffRefreshHz)==a.hz);
    assert(props["DPTimingModeId"]==a.timingId && props["Y700ActiveRefreshHz"]==a.hz);
    uint64_t w[6]={};
    assert(y700_get_timing_attributes_gated(ctx,w,true)==1);
    assert(w[0]==(1ull<<32)/a.hz && w[0]==w[2] && w[1]==w[3] && w[1]==(1000000000ull/a.hz)*3/125);
    assert(y700_get_timing_attributes_gated(ctx,w,false)==1);
    assert(w[0]==(1ull<<32)/165 && w[2]==(1ull<<32)/60 && w[4]==0 && w[5]==0);
}
}
int main(){
    assert(ensureMapped());
    setup(kModes[0]);
    for (failAppend=0; failAppend<4; ++failAppend) {
        modes.clear();
        assert(!y700_setup_timings(nullptr,nullptr,ctx) && !allocated);
    }
    failAppend=-1;
    field<uint32_t>(ctx,kOffRefreshHz)=73;
    assert(!y700_setup_timings(nullptr,nullptr,ctx));
    setup(kModes[0]);
#ifdef Y700_TM03
    bandwidthReady=false;
    assert(y700_set_digital_out_mode(ctx,kColorID,1003)==kIOReturnNotReady);
    assert(!writes && !timingUnconfirmed && timingMatches(kModes[0]));
    expectMode(kModes[0]);
    bandwidthReady=true;
    puts("PASS failed DRAM settlement leaves current mode and timing registers intact");
#endif
    fault=NoEdge;
    assert(y700_set_digital_out_mode(ctx,kColorID,1003)==kIOReturnNotReady);
    writes=0;
    assert(y700_set_digital_out_mode(ctx,kColorID,1003)==kIOReturnNotReady);
    assert(writes && timingUnconfirmed && gRegs.currentHz==120);
    expectMode(kModes[0]);
    fault=OK;
    assert(!y700_set_digital_out_mode(ctx,kColorID,1000));
    assert(!timingUnconfirmed && timingMatches(kModes[0]));
    regs[kIntf2Pa+kIntfHsyncCtl]^=1;
    writes=0;
    assert(!applyRefreshHz(120) && writes && timingMatches(kModes[0]));
#ifdef Y700_POWERKIT
    for(const auto &a:kModes){
        setup(a);
        paused=true;
        for(const auto &b:kModes){
            assert(applyRefreshHz(b.hz)==kIOReturnNotReady);
            assert(!locks && !writes);
        }
        paused=false;
        for (auto addr : {kDispCcGdscPage, kIntf1Pa+kIntfEn, kIntf2Pa+kIntfEn,
                          kDsi0Pa+kDsiCtrl, kDsi1Pa+kDsiCtrl}) {
            const auto saved=regs[addr];
            regs[addr]=0xffffffffu;
            for (const auto &b:kModes)
                assert(applyRefreshHz(b.hz)==kIOReturnNotReady && !writes && !locks);
            regs[addr]=saved;
        }
    }
    puts("PASS no timing register access while asleep, 80 invalid GDSC/INTF/DSI cases blocked");
#endif
    unsigned failcases=0;
    for(const auto &a:kModes) for(const auto &b:kModes){
        setup(a);
        auto result=y700_set_digital_out_mode(ctx,kColorID,b.timingId);
        assert(!result && (a.hz==b.hz ? !writes : writes>0));
        expectMode(b);
        assert(timingMatches(b));
        assert(y700_set_digital_out_mode(ctx,99,b.timingId)!=0);
        assert(y700_set_digital_out_mode(ctx,kColorID,1004)!=0);
        expectMode(b);
        if(a.hz==b.hz)continue;
        for(Fault f:{NoLatch,NoEdge,BrokenRight,MissingInterface,NoService,NoClock,Busy,Blank}){
            setup(a);fault=f;
            if(f==NoClock)regs[kDispCcGdscPage]=0;
            if(f==MissingInterface)regs[kIntf2Pa+kIntfEn]=0;
            if(f==Busy)regs[kCtl0Pa+kCtlFlush]=1;
            if(f==Blank)regs[kIntf1Pa+kIntfLineCount]=0;
            assert(y700_set_digital_out_mode(ctx,kColorID,b.timingId)!=0);
            expectMode(a);
            if(f>=MissingInterface)assert(!writes);
            fault=OK;
            regs[kDispCcGdscPage]=0x80000000;
            regs[kIntf2Pa+kIntfEn]=1;
            regs[kCtl0Pa+kCtlFlush]=0;
            regs[kIntf1Pa+kIntfLineCount]=500;
            assert(!y700_set_digital_out_mode(ctx,kColorID,a.timingId));
            assert(timingMatches(a));
            expectMode(a);
            ++failcases;
        }
    }
    std::printf("PASS default first, all 16 mode pairs, %u failure cases, no false success\n",failcases);
}
