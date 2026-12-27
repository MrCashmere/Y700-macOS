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
#ifdef Y700_TM03
#include "../y700-macos/drivers/soc/display/NativeGopDisplay/GopRefresh.h"
#include "Bandwidth.h"
static y700bw::State shared;
#endif
static bool bandwidthReady = true;
#ifdef Y700_TM03
namespace { void settled(); }
static unsigned published, cancelled, forwardedFrames;
extern "C" void y700_bw_abort_mode() {
    ++cancelled;
    shared.abortMode();
}
#endif
extern "C" bool y700_bw_mode(unsigned lines, unsigned hz, bool confirmed) {
    assert((hz == 60 && lines == 6800) || (hz == 120 && lines == 3400) ||
           ((hz == 90 || hz == 165) && lines == 3120) || (hz == 144 && lines == 3575));
#ifdef Y700_TM03
    if (confirmed || bandwidthReady) shared.mode(lines,hz,confirmed);
    if (confirmed) ++published;
    else if (bandwidthReady) settled();
#endif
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
#ifdef Y700_TM03_PANEL_144
static_assert(kModeCount == 5 && findByTimingId(1002)->hz == 144);
static_assert(kModes[2].dsiTotal() == 0x0df6014f && kModes[2].intfVsyncPeriod() == 1201200);
static_assert(kModes[2].intfProgFetch() == 1196833);
constexpr unsigned publishedHz[] = {120, 165, 144, 90, 60};
constexpr unsigned scores[] = {1005, 1004, 1003, 1002, 1001};
static_assert(y700bw::scanout(1904,3575,144) == y700bw::maximum);
#else
static_assert(kModeCount == 4 && !findByHz(144) && !findByTimingId(1004));
constexpr unsigned publishedHz[] = {120, 60, 90, 165};
constexpr unsigned scores[] = {1000, 990, 995, 998};
#endif
constexpr unsigned pairs = kModeCount*kModeCount, directed = pairs-kModeCount;
struct Timing { uint8_t head[16]; uint64_t id; uint32_t score; uint32_t hz; };
std::vector<Timing> modes;
std::map<uintptr_t,uint32_t> regs;
std::map<std::string,uint64_t> props;
int locks, writes, allocated, failAppend=-1;
enum Fault { OK, NoLatch, NoEdge, BrokenRight, MissingInterface, NoService, NoClock, Busy, Blank };
Fault fault;
#ifdef Y700_TM03
bool timingMatches(const HardwareMode &m) { return checkTiming(m) == TimingCheck::matched; }
constexpr uint32_t countEnable=0xa8, linkStatus=0x26c;
enum class Change { None, FreezeRight, ResetLeft, ResetRight, CountLost, Stopped, DsiLost,
                    Fetch, Start, End, Width, ActiveV, ActiveH, LateRight,
                    LateBlank, PeerBlank, LostClock, PendingFlush };
Change change;
enum class Sample { entry, quick, prepared, active, final, changed };
struct ConfigRead {
    uintptr_t address = 0;
    Sample fault{};
    bool prepared = false, flushed = false;
    unsigned earlyReads = 0, lateReads = 0, failures = 0, midWrite = 0;
} configRead;
unsigned delayTicks;
enum class Motion { off, live, stuckLine, stuckFrame, skew, reset, lost, afterVote };
Motion motion;
unsigned samples;
void settled() {
    configRead.prepared = true;
    if (motion == Motion::afterVote) regs[kIntf2Pa+countEnable] = 3;
    if (configRead.fault == Sample::changed) regs[configRead.address] = 0x48;
    if (change==Change::LateBlank) regs[kIntf1Pa+kIntfLineCount]=0;
    if (change==Change::PeerBlank) regs[kIntf2Pa+kIntfLineCount]=0;
    if (change==Change::LostClock) regs[kDispCcGdscPage]=~0u;
    if (change==Change::PendingFlush) regs[kCtl0Pa+kCtlFlush]=1;
}
#endif
bool paused = false;
uint32_t rd32(uintptr_t addr) {
    assert(!paused);
#ifdef Y700_TM03
    auto &c = configRead;
    if (addr == c.address) {
        if (writes && !c.flushed) ++c.midWrite;
        const auto sample = c.flushed ? (++c.lateReads == 1 ? Sample::active : Sample::final) :
                            c.prepared ? Sample::prepared : (++c.earlyReads == 1 ? Sample::entry : Sample::quick);
        if (sample == c.fault && !c.failures) {
            ++c.failures;
            return ~0u;
        }
    }
#endif
    return regs[addr];
}
void wr32(uintptr_t addr,uint32_t val){
    assert(locks==1);
    ++writes;
    regs[addr]=val;
    if (addr==kCtl0Pa+kCtlFlush){
        assert(regs[kCtl0Pa+kCtlIntfFlush]==6 && regs[kCtl0Pa+kCtlPeriphFlush]==6);
        if (fault!=NoLatch) regs[addr]=0;
        if (fault!=NoEdge) ++regs[kIntf1Pa+kIntfFrameCount];
        if (fault==BrokenRight) regs[kDsi1Pa+kDsiTotal]^=1;
#ifdef Y700_TM03
        configRead.flushed = true;
        if (change!=Change::FreezeRight && change!=Change::LateRight)
            ++regs[kIntf2Pa+kIntfFrameCount];
        if (change==Change::ResetLeft) regs[kIntf1Pa+kIntfFrameCount]=0;
        if (change==Change::ResetRight) regs[kIntf2Pa+kIntfFrameCount]=0;
        if (change==Change::CountLost) regs[kIntf2Pa+countEnable]=0;
        if (change==Change::Stopped) regs[kIntf2Pa+linkStatus]=0;
        if (change==Change::DsiLost) regs[kDsi0Pa+kDsiCtrl]=~0u;
        if (change==Change::Fetch) regs[kIntf2Pa+kIntfProgFetch]^=1;
        if (change==Change::Start) regs[kIntf1Pa+kIntfDispVStart]^=1;
        if (change==Change::End) regs[kIntf2Pa+kIntfDispVEnd]^=1;
        if (change==Change::Width) regs[kIntf1Pa+kIntfVsyncWidth]^=1;
        if (change==Change::ActiveV) regs[kDsi1Pa+kDsiActiveV]^=1;
        if (change==Change::ActiveH) regs[kDsi0Pa+kDsiActiveH]^=1;
#endif
    }
}
static unsigned priorID, committedID, queries;
static void expectBlock(unsigned);
static void assertReset();
extern "C" {
void IOLog(const char *, ...){}
#ifdef Y700_TM03
void IODelay(unsigned us){
    if (motion!=Motion::off && us==50 && !writes) {
        for (auto base : {kIntf1Pa,kIntf2Pa}) {
            auto &line=regs[base+kIntfLineCount];
            line=(line+20)%3400;
            if (line<20) ++regs[base+kIntfFrameCount];
        }
    }
    if (change==Change::LateRight && us==250 && ++delayTicks==60)
        ++regs[kIntf2Pa+kIntfFrameCount];
}
#else
void IODelay(unsigned){}
#endif
void IOSleep(unsigned ms){
#ifdef Y700_TM03
    if (motion==Motion::off) return;
    assert(ms==1 && locks==1 && !writes && ++samples <= 50);
    // A 120 Hz source advances 408 lines/ms. Offset only the peer fault.
    for (auto base : {kIntf1Pa,kIntf2Pa}) {
        const bool peer = base == kIntf2Pa;
        auto &line=regs[base+kIntfLineCount];
        auto &frame=regs[base+kIntfFrameCount];
        const unsigned pos = 500 + samples*408;
        if (!peer || motion!=Motion::stuckLine) line=pos%3400;
        if ((pos-408)/3400!=pos/3400 && (!peer || motion!=Motion::stuckFrame))
            frame += peer && motion==Motion::skew ? 3 : 1;
        if (peer && motion==Motion::reset) frame=0;
        if (peer && motion==Motion::lost) regs[base+linkStatus]=0;
    }
#else
    (void)ms;
#endif
}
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
    if ((v[14]>>16)==144) {
        assert(v[14]==144u<<16 && v[1]==2064 && v[9]==3575 && v[17]==1062547200);
        assert(v[11]==4 && v[12]==50 && v[13]==481);
    }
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
    if (committedID && std::strcmp(key, "DPTimingModeId")==0) {
        assert(val == committedID);
        assertReset();
        expectBlock(committedID);
        ++queries;
        return false;
    }
    props[key]=val;
    return true;
}
void *nativeGopDpuService(void *d,bool){return fault==NoService?nullptr:d;}
IOReturn ioServiceCallPlatformFn(void *,const char *name,bool,void *hz,void *,void *,void *){
    int32_t res=-1;
    if (priorID) { expectBlock(priorID); ++queries; }
    assert(y700_dpu_vsync_or_refresh(name,hz,&res));
    if (priorID) { expectBlock(priorID); ++queries; }
    return res;
}
#ifdef Y700_TM03
bool dpuVsyncFunction(const void *name,void *arg,IOReturn *result){
    assert(osSymbolIsEqualTo(name,kSm8750DpuVsyncFunction));
    auto &r = *static_cast<Sm8750DpuVsyncRequest *>(arg);
    forwardedFrames = r.idleFrames;
    r.irqLive = !paused;
    *result = kIOReturnSuccess;
    return true;
}
#else
bool dpuVsyncFunction(const void *,void *,IOReturn *){return false;}
#endif
void *dpuFlipTransactionLock(){return &locks;}
#ifdef Y700_POWERKIT
bool y700_scanout_blocked(){assert(locks==1);return paused;}
#endif
bool osSymbolIsEqualTo(const void *s,const char *name){return std::strcmp(static_cast<const char *>(s),name)==0;}
void *ioDeviceMemoryWithRange(uint64_t p,uint64_t){return reinterpret_cast<void *>(p);}
void *ioMemoryDescriptorMap(void *p,uint32_t){return p;}
uintptr_t ioMemoryMapGetVirtualAddress(void *p){return reinterpret_cast<uintptr_t>(p);}
}
struct task {} client;
const unsigned long long parameter = 17;
struct IOMobileFramebufferLegacy {
    virtual IOReturn get_block_size(task *who, unsigned block, unsigned *size) {
        assert(who == &client && block == 9 && size);
        *size = 1;
        return 21;
    }
    virtual IOReturn get_block(task *who, unsigned block, unsigned off, const unsigned long long *args,
                               unsigned count, unsigned char *out, unsigned long bytes) const {
        assert(who == &client && block == 9 && off == 13 && args == &parameter && count == 1 && bytes == 1);
        *out = 0x5a;
        return 22;
    }
};
struct NativeGopDisplay final : IOMobileFramebufferLegacy {
    static constexpr uint32_t kColorID = y700refresh::kColorID;
    alignas(16) std::array<unsigned char,16384> bytes;
#include "ModeBlock.inc"
} display;
void *ctx = &display;

static void expectBlock(unsigned id) {
    unsigned size = 0;
    assert(!display.get_block_size(&client,0x41,&size) && size == 44);
    uint8_t buf[46];
    memset(buf,0xa5,sizeof buf);
    assert(!display.get_block(&client,0x41,0,nullptr,0,buf+1,size));
    const uint32_t expected[11] = {0,100,id};
    assert(buf[0] == 0xa5 && buf[45] == 0xa5 && !memcmp(buf+1,expected,44));
}
static void assertReset() {
    for (auto off : {kOffVblDue,kOffPeriodWindowStart,kOffPeriodLastEdge,kOffCalibratedPeriodAbs,kOffLastVsyncNotifyAbs})
        assert(!field<uint64_t>(ctx,off));
    assert(!field<uint32_t>(ctx,kOffPeriodSteps) && !field<uint64_t>(ctx,kOffPeriodAbs));
}
static void blockErrors() {
    unsigned size = 0;
    uint8_t buf[45]{};
    assert(display.get_block_size(&client,9,&size) == 21 && size == 1);
    assert(display.get_block(&client,9,13,&parameter,1,buf,size) == 22 && buf[0] == 0x5a);
    memset(buf,0xa5,sizeof buf);
    assert(display.get_block_size(&client,0x41,nullptr) == kIOReturnBadArgument);
    assert(display.get_block(&client,0x41,0,nullptr,0,nullptr,44) == kIOReturnBadArgument);
    for (auto n : {0ul,43ul,45ul,~0ul})
        assert(display.get_block(&client,0x41,0,nullptr,0,buf,n) == kIOReturnBadArgument);
    assert(display.get_block(&client,0x41,1,nullptr,0,buf,44) == kIOReturnBadArgument);
    field<uint32_t>(ctx,kOffRefreshHz) = 73;
    assert(display.get_block(&client,0x41,0,nullptr,0,buf,44) == kIOReturnNotReady);
    for (auto byte : buf) assert(byte == 0xa5);
}
void setup(const HardwareMode &a){
    display.bytes.fill(0); props.clear(); modes.clear();regs.clear();fault=OK;writes=0;
#ifdef Y700_TM03
    change=Change::None;
    delayTicks=0;
    motion=Motion::off; samples=0;
    configRead={};
#endif
    field<uint32_t>(ctx,kOffRefreshHz)=a.hz;
    field<uint64_t>(ctx,kOffVideoWidth)=1904;
    field<uint64_t>(ctx,kOffVideoHeight)=3040;
    assert(y700_setup_timings(nullptr,nullptr,ctx)==a.timingId);
    assert(!allocated && modes.size()==kModeCount && modes[0].hz==a.hz);
    unsigned mask=0;
    unsigned next = 0;
    for(auto &m:modes){
        assert(m.id >= 1000 && m.id < 1000+kModeCount);
        const unsigned index = unsigned(m.id-1000);
        assert(publishedHz[index] == m.hz && scores[index] == m.score);
        if (&m != &modes.front()) {
            if (publishedHz[next] == a.hz) ++next;
            assert(index == next++);
        }
        auto *spec=findByTimingId(m.id);
        assert(spec && spec->hz==m.hz && spec->score==m.score);
        mask|=1u<<(m.id-1000);
    }
    assert(mask==(1u<<kModeCount)-1);
    regs[kDispCcGdscPage]=0x80000000;
    for(uintptr_t base:{kIntf1Pa,kIntf2Pa}){
        regs[base+kIntfEn]=1;
#ifdef Y700_TM03
        regs[base+countEnable]=3;
        regs[base+linkStatus]=1;
        regs[base+kIntfFrameCount]=120;
        regs[base+kIntfDispVStart]=a.intfDispVStart();
        regs[base+kIntfDispVEnd]=a.intfDispVEnd();
        regs[base+kIntfVsyncWidth]=a.intfVsyncWidth();
        regs[base+kIntfProgFetch]=a.intfProgFetch();
        regs[base+kIntfConfig]=0x80000000u;
#endif
        regs[base+kIntfVsyncPeriod]=a.intfVsyncPeriod();
        regs[base+kIntfHsyncCtl]=a.intfHsyncCtl();
        regs[base+kIntfLineCount]=500;
    }
    for(uintptr_t base:{kDsi0Pa,kDsi1Pa}){
        regs[base+kDsiCtrl]=1;
#ifdef Y700_TM03
        regs[base+kDsiActiveH]=y700refresh::kDsiActiveH;
        regs[base+kDsiActiveV]=a.dsiActiveV();
        regs[base+kDsiActiveHsync]=y700refresh::kDsiActiveHsync;
        regs[base+kDsiVsyncHpos]=y700refresh::kDsiVsyncHpos;
        regs[base+kDsiVsyncVpos]=y700refresh::kDsiVsyncVpos;
#endif
        regs[base+kDsiTotal]=a.dsiTotal();
    }
    assert(!y700_set_digital_out_mode(ctx,100,a.timingId));
    assert(props["Y700ActiveRefreshHz"]==a.hz);
}
void expectMode(const HardwareMode &a){
    expectBlock(a.timingId);
    assert(locks==0 && field<uint32_t>(ctx,kOffRefreshHz)==a.hz);
    assert(props["DPTimingModeId"]==a.timingId && props["Y700ActiveRefreshHz"]==a.hz);
    uint64_t w[6]={};
    assert(y700_get_timing_attributes_gated(ctx,w,true)==1);
    assert(w[0]==(1ull<<32)/a.hz && w[0]==w[2] && w[1]==w[3] && w[1]==(1000000000ull/a.hz)*3/125);
    assert(y700_get_timing_attributes_gated(ctx,w,false)==1);
    assert(w[0]==(1ull<<32)/165 && w[2]==(1ull<<32)/60 && w[4]==0 && w[5]==0);
}
#ifdef Y700_TM03
unsigned vsyncWindow(unsigned op, unsigned frames=0) {
    Sm8750DpuVsyncRequest r{};
    r.size=sizeof r;
    r.version=kSm8750DpuVsyncVersion;
    r.op=op;
    r.idleFrames=frames;
    IOReturn result=-1;
    assert(y700_dpu_vsync_or_refresh(kSm8750DpuVsyncFunction,&r,&result));
    assert(!result && r.idleFrames==frames && r.irqLive==!paused);
    return forwardedFrames;
}

void wakeCalibration() {
    for (const auto &m : kModes) {
        setup(m);
        assert(!applyRefreshHz(m.hz));
        constexpr auto activity=kSm8750DpuVsyncActivity;
        const unsigned normal=(m.hz+3)/4;
        assert(vsyncWindow(activity)==96 && vsyncWindow(activity)==normal);
        // The subscription survives display-off. The first successful
        // direct flip clears refreshLeft, so no later ticks renew the IRQ.
        for (bool duringPause : {false,true}) {
            assert(!vsyncWindow(kSm8750DpuVsyncDisable));
            if (duringPause) {
                paused=true;
                vsyncWindow(activity);
                paused=false;
            }
            assert(!vsyncWindow(kSm8750DpuVsyncQuery));
            assert(vsyncWindow(activity,7)==7);
            const unsigned window=vsyncWindow(activity);
            goprefresh::VblankPeriodTracker tracker{};
            const auto period=goprefresh::periodNs(m.hz);
            for (unsigned i=1; i<=window; ++i) tracker.record(i*period, period);
            assert(window==96 && tracker.calibrated() && tracker.periodAbs==period);
            assert(vsyncWindow(activity)==normal && !writes);
        }
    }
    puts("PASS TM03 wake calibration without re-registration or refresh copies, then normal idle");
}

void zeroReadback() {
    const auto &a=*findByHz(120), &b=*findByHz(165);
    for (auto scenario : {Motion::live, Motion::stuckLine, Motion::stuckFrame,
                          Motion::skew, Motion::reset, Motion::lost, Motion::afterVote}) {
        setup(a);
        assert(!applyRefreshHz(a.hz));
        const auto before=published, aborts=cancelled;
        motion=scenario;
        for (auto base : {kIntf1Pa,kIntf2Pa}) regs[base+countEnable]=0;
        const auto result=y700_set_digital_out_mode(ctx,kColorID,b.timingId);
        assert(!locks);
        if (scenario==Motion::live) {
            assert(!result && writes && published==before+1 && timingMatches(b));
            assert(samples>=16 && samples<=50);
            expectMode(b);
        } else {
            assert(result==kIOReturnNotReady && !writes && published==before);
            assert(cancelled==aborts+unsigned(scenario==Motion::afterVote));
            expectMode(a);
        }
    }
    for (auto off : {kIntfHsyncCtl, kIntfVsyncPeriod, kIntfLineCount}) {
        setup(a);
        regs[kIntf1Pa+countEnable]=regs[kIntf2Pa+countEnable]=0;
        regs[kIntf2Pa+off]=~0u;
        motion=Motion::live;
        assert(applyRefreshHz(b.hz)==kIOReturnNotReady && !writes && !locks && !samples);
    }
    for (unsigned mask : {1u,2u,3u,~0u}) {
        setup(a);
        regs[kIntf1Pa+countEnable]=0;
        regs[kIntf2Pa+countEnable]=mask;
        assert(applyRefreshHz(b.hz)==kIOReturnNotReady && !writes && !locks);
    }
    setup(a);
    regs[kIntf1Pa+countEnable]=regs[kIntf2Pa+countEnable]=0;
    regs[kIntf1Pa+kIntfFrameCount]=regs[kIntf2Pa+kIntfFrameCount]=~0u;
    motion=Motion::live;
    assert(!applyRefreshHz(a.hz) && !writes && !locks && samples>=16);
    puts("PASS TB322FC zero COUNT_EN with two live links, rollover and rejected counter faults");
}

void scanWindow() {
    for (const auto &a : kModes) {
        setup(a);
        assert(!applyRefreshHz(a.hz));
        const bool early=a.hz!=120 && a.hz!=60;
        const unsigned first=early ? 120 : 335;
        assert(first*a.htotal()>a.intfDispVStart() && 2501*a.htotal()<=a.intfDispVEnd()+1);
        uint32_t line=0;
        for (unsigned i=0; i<2; ++i) {
            const auto base=gRegs.intf[i];
            auto &scan=regs[base+kIntfLineCount];
            for (auto n : {0u,119u,120u,122u,333u,334u,335u,2500u,2501u,~0u}) {
                scan=n;
                assert(activeWindow(line)==(n>=first && n<=2500));
            }
            scan=122;
            timingUnconfirmed=true;
            assert(!activeWindow(line));
            timingUnconfirmed=false;
            for (auto word : {base+kIntfHsyncCtl,base+kIntfDispVStart,gRegs.dsi[i]+kDsiActiveV}) {
                regs[word]^=1;
                assert(!activeWindow(line));
                regs[word]^=1;
            }
            scan=500;
        }
    }
    puts("PASS dual active lines, back porch, short-porch modes, uncertain and divergent timings");
}
#endif
}
int main(){
    assert(ensureMapped());
    blockErrors();
    for (const auto &a : kModes) for (const auto &b : kModes) {
        if (a.hz == b.hz) continue;
        setup(a);
        for (auto off : {kOffVblDue,kOffPeriodWindowStart,kOffPeriodLastEdge,kOffCalibratedPeriodAbs,kOffLastVsyncNotifyAbs})
            field<uint64_t>(ctx,off) = 42;
        field<uint32_t>(ctx,kOffPeriodSteps) = 7;
        field<uint64_t>(ctx,kOffPeriodAbs) = 42;
        priorID = a.timingId;
        committedID = b.timingId;
        queries = 0;
        assert(y700_set_digital_out_mode(ctx,kColorID,b.timingId) == kIOReturnNoResources);
        assert(queries == 3 && props["DPTimingModeId"] == a.timingId);
        expectBlock(b.timingId);
        priorID = committedID = 0;
        assert(!y700_set_digital_out_mode(ctx,kColorID,a.timingId));
        expectMode(a);
    }
    assert(!y700_set_digital_out_mode(ctx,kColorID,1000));
    expectMode(kModes[0]);
    puts("PASS mode block 0x41, exact size, forwarding, transaction snapshots and property failure");
    // Replay the same numeric requests against both independently built ABIs.
    for (unsigned i=0; i<kModeCount; ++i) {
        setup(kModes[0]);
        assert(!y700_set_digital_out_mode(ctx,kColorID,1000+i));
        assert(props["Y700ActiveRefreshHz"] == publishedHz[i]);
        assert(props["DPTimingModeId"] == 1000+i);
        assert(timingMatches(*findByHz(publishedHz[i])));
        assert(!y700_set_digital_out_mode(ctx,kColorID,1000));
        assert(gRegs.currentHz == 120 && timingMatches(kModes[0]));
    }
    setup(kModes[0]);
    for (failAppend=0; failAppend<int(kModeCount); ++failAppend) {
        modes.clear();
        assert(!y700_setup_timings(nullptr,nullptr,ctx) && !allocated);
    }
    failAppend=-1;
    field<uint32_t>(ctx,kOffRefreshHz)=73;
    assert(!y700_setup_timings(nullptr,nullptr,ctx));
    setup(kModes[0]);
#ifdef Y700_TM03
    bandwidthReady=false;
    assert(y700_set_digital_out_mode(ctx,kColorID,findByHz(165)->timingId)==kIOReturnNotReady);
    assert(!writes && !timingUnconfirmed && timingMatches(kModes[0]));
    expectMode(kModes[0]);
    bandwidthReady=true;
    puts("PASS failed DRAM settlement leaves current mode and timing registers intact");
#endif
    fault=NoEdge;
    assert(y700_set_digital_out_mode(ctx,kColorID,findByHz(165)->timingId)==kIOReturnNotReady);
    writes=0;
    assert(y700_set_digital_out_mode(ctx,kColorID,findByHz(165)->timingId)==kIOReturnNotReady);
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
    printf("PASS no timing register access while asleep, %u invalid GDSC/INTF/DSI cases blocked\n",5*pairs);
#endif
#ifdef Y700_TM03
    wakeCalibration();
    scanWindow();
    zeroReadback();
    unsigned configCases = 0;
    for (const auto &a : kModes) for (const auto &b : kModes) {
        if (a.hz == b.hz) continue;
        for (auto base : {kIntf1Pa, kIntf2Pa}) {
            const auto address = base+kIntfConfig;
            for (auto sample : {Sample::final, Sample::active, Sample::entry, Sample::quick, Sample::prepared}) {
                setup(a);
                assert(!applyRefreshHz(a.hz));
                const auto count = published;
                configRead = {address, sample};
                const bool lateFault = sample == Sample::final || sample == Sample::active;
                const auto result = sample == Sample::quick ? applyRefreshHz(a.hz) :
                    y700_set_digital_out_mode(ctx,kColorID,b.timingId);
                if (result != kIOReturnNotReady)
                    std::fprintf(stderr, "INTF sample %u, injected %u, result %#x, writes %d, publications %u\n",
                                 unsigned(sample), configRead.failures, unsigned(result), writes, published-count);
                assert(configRead.failures == 1 && result == kIOReturnNotReady);
                assert(!configRead.midWrite && bool(writes) == lateFault && timingUnconfirmed == lateFault);
                assert(published == count && gRegs.currentHz == a.hz && !locks);
                expectMode(a);
                configRead = {};
                if (lateFault) {
                    // An unreadable retry cannot clear the preceding uncertain commit.
                    writes = 0;
                    configRead = {address, Sample::prepared};
                    assert(y700_set_digital_out_mode(ctx,kColorID,a.timingId) == kIOReturnNotReady);
                    assert(configRead.failures == 1 && !writes && timingUnconfirmed && published == count);
                    expectMode(a);
                    configRead = {};
                    assert(!y700_set_digital_out_mode(ctx,kColorID,a.timingId));
                    assert(writes && !timingUnconfirmed && timingMatches(a));
                }
                assert(!y700_set_digital_out_mode(ctx,kColorID,b.timingId));
                expectMode(b);
                ++configCases;
            }
            // A valid control with fetch disabled still needs reprogramming.
            setup(a);
            regs[address] = 0x24;
            assert(!applyRefreshHz(a.hz) && writes && regs[address] == 0x80000024u);
            assert(!timingUnconfirmed && timingMatches(a) && !locks);
            setup(a);
            configRead = {address, Sample::changed};
            assert(!y700_set_digital_out_mode(ctx,kColorID,b.timingId));
            assert(!configRead.midWrite && regs[address] == 0x80000048u);
            expectMode(b);
        }
    }
    assert(configCases == 10*directed);
    printf("PASS %u single invalid INTF reads, no unconfirmed publication, recovery and valid fetch repair\n",configCases);
    unsigned mismatches=0, unsafe=0, late=0, cases=0, preflightCases=0;
    for (const auto &a:kModes) for (const auto &b:kModes) {
        if (a.hz==b.hz) continue;
        setup(a);
        assert(!applyRefreshHz(a.hz));
        bandwidthReady=false;
        const auto before=published;
        assert(y700_set_digital_out_mode(ctx,kColorID,b.timingId)==kIOReturnNotReady);
        assert(!writes && !timingUnconfirmed && timingMatches(a) && published==before);
        expectMode(a);
        bandwidthReady=true;
        assert(!y700_set_digital_out_mode(ctx,kColorID,b.timingId));
        expectMode(b);
        for (Change inject : {Change::FreezeRight,Change::ResetLeft,Change::ResetRight,
                              Change::CountLost,Change::Stopped,Change::DsiLost,
                              Change::Fetch,Change::Start,Change::End,Change::Width,
                              Change::ActiveV,Change::ActiveH,Change::LateBlank,
                              Change::PeerBlank,Change::LostClock,Change::PendingFlush}) {
            setup(a);
            assert(!applyRefreshHz(a.hz));
            const auto previous=published, aborts=cancelled;
            const auto oldVote=shared.panel;
            writes=0;
            change=inject;
            const auto ret=y700_set_digital_out_mode(ctx,kColorID,b.timingId);
            const bool preflight=inject>=Change::LateBlank;
            ++cases;
            if (preflight) ++preflightCases;
            if (preflight && writes) ++unsafe;
            if (ret!=kIOReturnNotReady || published!=previous || gRegs.currentHz!=a.hz) {
                ++mismatches;
                continue;
            }
            expectMode(a);
            assert(timingUnconfirmed==!preflight && cancelled==aborts+unsigned(preflight));
            const auto targetVote=y700bw::scanout(1904,b.vtotal(),b.hz);
            assert(shared.panel==(preflight ? oldVote : y700bw::maxRate(oldVote,targetVote)));
            change=Change::None;
            regs[kDispCcGdscPage]=0x80000000;
            regs[kIntf1Pa+kIntfLineCount]=regs[kIntf2Pa+kIntfLineCount]=500;
            regs[kIntf2Pa+countEnable]=3;
            regs[kIntf2Pa+linkStatus]=regs[kDsi0Pa+kDsiCtrl]=1;
            regs[kCtl0Pa+kCtlFlush]=0;
            assert(!y700_set_digital_out_mode(ctx,kColorID,a.timingId));
            assert(timingMatches(a) && !timingUnconfirmed);
            expectMode(a);
        }
        setup(a);
        change=Change::LateRight;
        assert(!y700_set_digital_out_mode(ctx,kColorID,b.timingId));
        if (delayTicks!=60) ++late;
        expectMode(b);
        setup(a);
        regs[kIntf1Pa+kIntfFrameCount]=regs[kIntf2Pa+kIntfFrameCount]=UINT32_MAX;
        assert(!y700_set_digital_out_mode(ctx,kColorID,b.timingId));
        expectMode(b);
    }
    printf("TM03 refresh %u injected, %u false confirmations, %u unsafe writes, %u premature returns\n",
           cases,mismatches,unsafe,late);
    fflush(stdout);
    assert(cases==16*directed && preflightCases==4*directed && !mismatches && !unsafe && !late);
    puts("PASS TM03 refresh dual counters, rollover, delayed peer, timing readback and post-vote window");
    for (auto dp : {0u, y700bw::scanout(2560,1481,240), y700bw::scanout(3840,2250,60)}) {
        shared.dp=dp;
        for (const auto &a:kModes) for (const auto &b:kModes) {
            setup(a);
            assert(!applyRefreshHz(a.hz));
            assert(shared.vote().average==y700bw::scanout(1904,a.vtotal(),a.hz)+dp);
            assert(!y700_set_digital_out_mode(ctx,kColorID,b.timingId));
            const auto expect=y700bw::scanout(1904,b.vtotal(),b.hz)+dp;
            assert(shared.vote().average==expect);
            shared.sleeping=true;
            assert(shared.vote().average==dp);
            shared.sleeping=false;
            assert(shared.vote().average==expect);
        }
    }
    shared.dp=0;
    puts("PASS all panel rates and shared vote with no DP, QHD240 and UHD60");
    // Rebuild the active-first list after an interrupted publication.
    // The timing ID returned to createDisplayAttributes must remain the user's.
    for (const auto &selected : kModes) {
        setup(kModes[0]);
        assert(!y700_set_digital_out_mode(ctx,kColorID,selected.timingId));
        const int before=writes;
        const auto vote=shared.panel;
        assert(applyRefreshHz(30)==dpuBadArgument);
        for (failAppend=0; failAppend<int(kModeCount); ++failAppend) {
            modes.clear();
            assert(!y700_setup_timings(nullptr,nullptr,ctx) && !allocated);
            expectMode(selected);
        }
        failAppend=-1;
        modes.clear();
        const auto active=y700_setup_timings(nullptr,nullptr,ctx);
        assert(active==selected.timingId && modes.size()==kModeCount && modes.front().id==active);
        assert(!y700_set_digital_out_mode(ctx,kColorID,active));
        assert(writes==before && shared.panel==vote && timingMatches(selected));
        expectMode(selected);
    }
    puts("PASS selected panel mode survives partial enumeration and retry, no 30 Hz switch");
#endif
    unsigned failcases=0, tested=0, transitions=0;
    for(const auto &a:kModes) for(const auto &b:kModes){
        setup(a);
        auto result=y700_set_digital_out_mode(ctx,kColorID,b.timingId);
        assert(!result && (a.hz==b.hz ? !writes : writes>0));
        expectMode(b);
        assert(timingMatches(b));
        assert(y700_set_digital_out_mode(ctx,99,b.timingId)!=0);
        assert(y700_set_digital_out_mode(ctx,kColorID,1000+kModeCount)!=0);
        // Re-creating the display attributes must preserve the selected timing.
        modes.clear();
        assert(y700_setup_timings(nullptr,nullptr,ctx)==b.timingId);
        assert(!allocated && modes.size()==kModeCount && modes.front().hz==b.hz);
        expectMode(b);
        ++tested;
        if(a.hz==b.hz)continue;
        ++transitions;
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
    assert(tested==pairs && transitions==directed && failcases==8*directed);
    std::printf("PASS active first, %u mode pairs (%u transitions), %u failure cases, no false success\n",
                tested,transitions,failcases);
}
